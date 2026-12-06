// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The organising services that were inside view models (Apple §16.4.2, §16.4.4): Rename… with its optimistic write and
// Undo, and a run of the folder rules against the in-process server (lease, outbox, log).

#include "core/BatchRenameService.h"
#include "core/FolderRuleRunner.h"
#include "MockNextcloud.h"
#include "store/AccountStore.h"
#include "store/IndexQueries.h"
#include "store/OrganizeStore.h"
#include "store/Outbox.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace ncp;
using namespace Qt::StringLiterals;
using ncp::test::MockNextcloud;

static MediaItem item(FileId id, const QString &path, double time = 1'718'359'200)
{
    MediaItem m;
    m.fileId = id;
    m.path = path;
    m.name = path.section(u'/', -1);
    m.mimeType = u"image/jpeg"_s;
    m.kind = MediaKind::Image;
    m.etag = u"e"_s + QString::number(id);
    m.capturedAt = time;
    m.modifiedAt = time;
    m.uploadedAt = time;
    m.permissions.raw = u"RGDNVW"_s;
    return m;
}

class TestOrganizeServices : public QObject
{
    Q_OBJECT

    std::unique_ptr<QTemporaryDir> m_dir;
    std::unique_ptr<store::AccountStore> m_store;

    struct Op
    {
        QString kind;
        qint64 fileId = 0;
        QJsonObject payload;
    };
    QList<Op> operations()
    {
        QList<Op> result;
        auto s = m_store->db().prepare(u"SELECT kind, fileId, payload FROM operation ORDER BY id"_s);
        while (s.step())
            result.append({s.text(0), s.int64(1), QJsonDocument::fromJson(s.text(2).toUtf8()).object()});
        return result;
    }

    void addRule(const QString &id, domain::FolderRule::Action action)
    {
        domain::FolderRule rule;
        rule.id = id;
        rule.folder = u"/Inbox"_s;
        rule.action = action;
        rule.album = action == domain::FolderRule::Action::AddToAlbum ? u"Holiday"_s : QString();
        rule.includesExisting = true;
        rule.createdAt = 10;
        store::Organize::saveFolderRule(m_store->db(), rule);
    }

private Q_SLOTS:
    void init()
    {
        m_dir = std::make_unique<QTemporaryDir>();
        m_store = std::make_unique<store::AccountStore>(m_dir->filePath(u"library.sqlite"_s));
        m_store->migrate();
    }
    void cleanup()
    {
        m_store.reset();
        m_dir.reset();
    }

    void renamePlansOwnFilesInSelectionOrder()
    {
        auto shared = item(3, u"/Shared/c.jpg"_s);
        shared.mountType = u"shared"_s;
        auto readOnly = item(4, u"/Photos/d.jpg"_s);
        readOnly.permissions.raw = u"RG"_s;
        m_store->upsert({item(1, u"/Photos/a.jpg"_s, 1000), item(2, u"/Photos/b.jpg"_s, 2000), shared, readOnly,
                         item(9, u"/Photos/Trip 002.jpg"_s)});
        core::BatchRenameService service(*m_store);
        const auto plan = service.plan({2, 3, 4, 1}, u"Trip {counter}"_s, 1);
        QCOMPARE(plan.size(), size_t(2));
        // The selection's order; the counter follows the capture time; a name taken in the folder gets " (2)".
        QCOMPARE(plan[0].item.fileId, FileId(2));
        QCOMPARE(plan[0].newName, u"Trip 002 (2).jpg"_s);
        QCOMPARE(plan[1].item.fileId, FileId(1));
        QCOMPARE(plan[1].newName, u"Trip 001.jpg"_s);
        // Planning writes nothing.
        QVERIFY(operations().isEmpty());
    }

    void renameWritesAtOnceAndQueuesMoves()
    {
        auto still = item(5, u"/Photos/live.heic"_s, 3000);
        still.livePhotoPeer = 6;
        auto motion = item(6, u"/Photos/live.mov"_s, 3000);
        motion.kind = MediaKind::Video;
        motion.mimeType = u"video/quicktime"_s;
        motion.isLivePhotoVideo = true;
        motion.livePhotoPeer = 5;
        m_store->upsert({item(1, u"/Photos/a.jpg"_s, 1000), still, motion, item(7, u"/Photos/Day 1.jpg"_s, 500)});
        core::BatchRenameService service(*m_store);
        QString error;
        const auto undo = service.rename({1, 5, 7}, u"Day {counter:1}"_s, 1, &error);
        QVERIFY(error.isEmpty());
        // 7 keeps its name (no move); 1 and the Live Photo with its video move.
        QCOMPARE(undo.size(), 3);
        QCOMPARE(undo[0], (std::pair<FileId, QString>{1, u"/Photos/a.jpg"_s}));
        QCOMPARE(undo[1], (std::pair<FileId, QString>{5, u"/Photos/live.heic"_s}));
        QCOMPARE(undo[2], (std::pair<FileId, QString>{6, u"/Photos/live.mov"_s}));
        // The optimistic write (SPEC §4.2.4): name and path show at once.
        QCOMPARE(m_store->item(1)->name, u"Day 2.jpg"_s);
        QCOMPARE(m_store->item(1)->path, u"/Photos/Day 2.jpg"_s);
        QCOMPARE(m_store->item(5)->name, u"Day 3.heic"_s);
        QCOMPARE(m_store->item(6)->name, u"Day 3.mov"_s);
        QCOMPARE(m_store->item(6)->path, u"/Photos/Day 3.mov"_s);
        QCOMPARE(m_store->item(7)->name, u"Day 1.jpg"_s);
        // One MOVE per file in the outbox.
        const auto ops = operations();
        QCOMPARE(ops.size(), 3);
        for (const auto &op : ops)
            QCOMPARE(op.kind, u"move"_s);
        QCOMPARE(ops[0].fileId, qint64(1));
        QCOMPARE(ops[0].payload.value(u"destination").toString(), u"/Photos/Day 2.jpg"_s);
        QCOMPARE(ops[2].fileId, qint64(6));
        QCOMPARE(ops[2].payload.value(u"destination").toString(), u"/Photos/Day 3.mov"_s);

        // Undo: moves back to the paths before, the names with them.
        service.undo(undo);
        QCOMPARE(m_store->item(1)->path, u"/Photos/a.jpg"_s);
        QCOMPARE(m_store->item(1)->name, u"a.jpg"_s);
        QCOMPARE(m_store->item(5)->name, u"live.heic"_s);
        QCOMPARE(m_store->item(6)->path, u"/Photos/live.mov"_s);
        QCOMPARE(operations().size(), 6);
        QCOMPARE(operations().last().payload.value(u"destination").toString(), u"/Photos/live.mov"_s);
        // A second Undo of the same list finds everything in place.
        service.undo(undo);
        QCOMPARE(operations().size(), 6);
    }

    void renameInTheTopFolder()
    {
        m_store->upsert({item(1, u"/a.jpg"_s, 1000)});
        core::BatchRenameService service(*m_store);
        QCOMPARE(service.rename({1}, u"x"_s, 1).size(), 1);
        QCOMPARE(m_store->item(1)->path, u"/x.jpg"_s);
    }

    void indexQueries()
    {
        auto located = item(1, u"/Photos/2024/a.jpg"_s, 1000);
        located.latitude = 41.9;
        located.longitude = 12.5;
        auto newer = item(2, u"/Photos/b.jpg"_s, 2000);
        newer.latitude = 48.1;
        newer.longitude = 11.6;
        auto nowhere = item(3, u"/c.jpg"_s, 3000);
        nowhere.latitude = 0;
        nowhere.longitude = 0;
        m_store->upsert({located, newer, nowhere});
        auto &db = m_store->db();
        QCOMPARE(store::IndexQueries::recentLocatedIds(db, 10), (QList<FileId>{2, 1}));
        QCOMPARE(store::IndexQueries::recentLocatedIds(db, 1), (QList<FileId>{2}));
        QCOMPARE(store::IndexQueries::knownFolders(db, 10), (QStringList{u"/"_s, u"/Photos"_s, u"/Photos/2024"_s}));
        const auto names = store::IndexQueries::namesInFolders(db, {u"/Photos"_s, u"/"_s});
        QCOMPARE(names.value(u"/Photos"_s), (QSet<QString>{u"b.jpg"_s})); // not the files of folders below
        QCOMPARE(names.value(u"/"_s), (QSet<QString>{u"c.jpg"_s}));
        QVERIFY(!store::IndexQueries::ownAlbumId(db, u"Holiday"_s));
        store::PendingOperation create;
        create.kind = store::PendingOperation::Kind::AlbumCreate;
        create.payload[u"name"_s] = u"Holiday"_s;
        store::OutboxQueue::enqueue(*m_store, create);
        QCOMPARE(store::IndexQueries::ownAlbumId(db, u"holiDAY"_s).value_or(QString()), u"own:Holiday"_s);
    }

    // MARK: Folder rules

    void folderRulesRunQueuesAndLogs()
    {
        m_store->upsert({item(1, u"/Inbox/a.jpg"_s), item(2, u"/Inbox/b.jpg"_s), item(3, u"/Photos/c.jpg"_s)});
        addRule(u"album"_s, domain::FolderRule::Action::AddToAlbum);
        MockNextcloud server;
        server.intercept = [](const MockNextcloud::Seen &seen) -> std::optional<int> {
            if (!seen.path.endsWith(u"/.nextcloud-photos/folder-rules.lock"))
                return std::nullopt;
            return seen.method == "GET" ? 404 : seen.method == "PUT" ? 201 : 204;
        };
        core::FolderRuleRunner runner(*m_store, net::ServerConnection(server.url(), u"alice"_s, u"alice"_s, u"x"_s));
        QSignalSpy finished(&runner, &core::FolderRuleRunner::finished);
        runner.run(u"holder-1"_s, u"this-pc"_s);
        QVERIFY(runner.running());
        runner.run(u"holder-1"_s, u"this-pc"_s); // ignored while one runs
        QTRY_COMPARE(finished.count(), 1);
        QVERIFY(!runner.running());
        QCOMPARE(finished.first().at(0).toInt(), 2);
        QCOMPARE(finished.first().at(1).toString(), QString());
        // The lease was taken with a conditional write and given back.
        QCOMPARE(server.count("PUT", u"folder-rules.lock"_s), 1);
        for (const auto &seen : std::as_const(server.requests)) {
            if (seen.method == "PUT") {
                QCOMPARE(seen.headers.value("if-none-match"), QByteArray("*"));
                QVERIFY(seen.body.contains("holder-1"));
            }
        }
        QTRY_COMPARE(server.count("DELETE", u"folder-rules.lock"_s), 1);
        // The album is created (first), then the additions; the album shows them at once.
        const auto ops = operations();
        QCOMPARE(ops.size(), 3);
        QCOMPARE(ops[0].kind, u"albumCreate"_s);
        QCOMPARE(ops[0].payload.value(u"name").toString(), u"Holiday"_s);
        QCOMPARE(ops[1].kind, u"albumAdd"_s);
        QCOMPARE(ops[1].payload.value(u"albumId").toString(), u"own:Holiday"_s);
        QCOMPARE(ops[1].payload.value(u"userPath").toString(), u"/Inbox/a.jpg"_s);
        QCOMPARE(ops[2].fileId, qint64(2));
        QCOMPARE(store::Organize::handledFiles(m_store->db()).value(u"album"_s), (QSet<FileId>{1, 2}));
        const auto log = store::Organize::log(m_store->db());
        QCOMPARE(log.size(), size_t(1));
        QCOMPARE(log[0].count, 2);
        QCOMPARE(log[0].device, u"this-pc"_s);
        QCOMPARE(log[0].ruleName, u"New in /Inbox → album “Holiday”"_s);
        QVERIFY(log[0].error.isEmpty());

        // Nothing new: the next run neither asks for the lease nor writes.
        const auto requests = server.requests.size();
        runner.run(u"holder-1"_s, u"this-pc"_s);
        QTRY_COMPARE(finished.count(), 2);
        QCOMPARE(finished.last().at(0).toInt(), 0);
        QCOMPARE(server.requests.size(), requests);
        QCOMPARE(operations().size(), 3);
    }

    void folderRulesDoNotRunWithoutTheLease()
    {
        m_store->upsert({item(1, u"/Inbox/a.jpg"_s)});
        addRule(u"move"_s, domain::FolderRule::Action::MoveToDateFolders);
        MockNextcloud server;
        server.intercept = [](const MockNextcloud::Seen &seen) -> std::optional<int> {
            if (!seen.path.endsWith(u"/.nextcloud-photos/folder-rules.lock"))
                return std::nullopt;
            return seen.method == "GET" ? 404 : 412; // another device wrote it first
        };
        core::FolderRuleRunner runner(*m_store, net::ServerConnection(server.url(), u"alice"_s, u"alice"_s, u"x"_s));
        QSignalSpy finished(&runner, &core::FolderRuleRunner::finished);
        runner.run(u"holder-1"_s, u"this-pc"_s);
        QTRY_COMPARE(finished.count(), 1);
        QCOMPARE(finished.first().at(0).toInt(), 0);
        QCOMPARE(finished.first().at(1).toString(), u"Not run: another device is running the rules."_s);
        QVERIFY(operations().isEmpty());
        QCOMPARE(m_store->item(1)->path, u"/Inbox/a.jpg"_s);
        QVERIFY(store::Organize::handledFiles(m_store->db()).isEmpty());
        const auto log = store::Organize::log(m_store->db());
        QCOMPARE(log.size(), size_t(1));
        QCOMPARE(log[0].error, u"Not run: another device is running the rules."_s);
        QCOMPARE(server.count("DELETE"), 0);
    }

    void folderRulesMoveIntoDateFolders()
    {
        // 2024-06-14 10:00 UTC.
        m_store->upsert({item(1, u"/Inbox/a.jpg"_s, 1'718'359'200)});
        addRule(u"move"_s, domain::FolderRule::Action::MoveToDateFolders);
        const auto plan = core::FolderRuleRunner::plan(m_store->db());
        QCOMPARE(plan.rules.size(), 1);
        QCOMPARE(plan.steps.size(), 1);
        QCOMPARE(core::FolderRuleRunner::apply(*m_store, plan, u"this-pc"_s), 1);
        const auto ops = operations();
        QCOMPARE(ops.size(), 1);
        QCOMPARE(ops[0].kind, u"move"_s);
        QCOMPARE(ops[0].payload.value(u"destination").toString(), plan.steps[0].destination);
        QVERIFY(plan.steps[0].destination.startsWith(u"/Inbox/2024/06/"));
        // Moved at once in the index; handled, so the rule does not plan it again.
        QCOMPARE(m_store->item(1)->path, plan.steps[0].destination);
        QVERIFY(core::FolderRuleRunner::plan(m_store->db()).steps.isEmpty());
        QCOMPARE(store::Organize::log(m_store->db()).front().ruleName, u"New in /Inbox → /Inbox/{year}/{month}"_s);
    }
};

QTEST_GUILESS_MAIN(TestOrganizeServices)
#include "test_organize_services.moc"
