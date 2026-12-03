// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Tag memberships copied from the server (Apple §7.10) never undo a tag assignment the user made meanwhile: one
// queued in the outbox while the refresh waited for the server keeps its local state.

#include "MockNextcloud.h"
#include "net/LabelsApi.h"
#include "store/AccountStore.h"
#include "store/DiscoverStore.h"
#include "store/LabelSync.h"
#include "store/Outbox.h"

#include <QTemporaryDir>
#include <QTest>

using namespace ncp;
using namespace ncp::store;
using namespace Qt::StringLiterals;
using ncp::test::MockNextcloud;

class TestLabelSync : public QObject
{
    Q_OBJECT

    static MediaItem item(FileId id, const QString &path)
    {
        MediaItem m;
        m.fileId = id;
        m.path = path;
        m.name = path.section(u'/', -1);
        m.mimeType = u"image/jpeg"_s;
        m.kind = MediaKind::Image;
        m.etag = u"e"_s + QString::number(id);
        m.capturedAt = 1000;
        return m;
    }

    static void assign(AccountStore &store, qint64 tagId, FileId fileId)
    {
        PendingOperation op;
        op.kind = PendingOperation::Kind::TagAssign;
        op.fileId = fileId;
        op.payload = {{u"tagId"_s, tagId}, {u"tagName"_s, u"Beach"_s}};
        OutboxQueue::enqueue(store, op);
    }

private Q_SLOTS:
    void anAssignmentQueuedDuringTheRefreshStays()
    {
        QTemporaryDir dir;
        MockNextcloud server;
        server.addFile(u"/Photos/a.jpg"_s, 7, 1000);
        server.addFile(u"/Photos/b.jpg"_s, 8, 1000);
        server.tags = {{5, u"Beach"_s, {7}}};
        AccountStore store(dir.filePath(u"library.sqlite"_s));
        store.migrate();
        store.upsert({item(7, u"/Photos/a.jpg"_s), item(8, u"/Photos/b.jpg"_s)});
        // The user tags b.jpg while the refresh reads the tag's files.
        server.before = [&](const MockNextcloud::Seen &seen) {
            if (seen.method == "REPORT")
                assign(store, 5, 8);
        };
        const net::LabelsApi api(net::ServerConnection(server.url(), u"alice"_s, u"alice"_s, u"x"_s));
        LabelSync labels(store, api);
        QVERIFY(labels.isDue(1e9));
        labels.refreshTags(true);
        QCOMPARE(DiscoverStore(store).tagMembersAmong(5, {7, 8}), (QSet<FileId>{8}));
        // Once the assignment is sent, the next refresh takes the server's list.
        store.db().exec(u"DELETE FROM operation"_s);
        server.before = {};
        server.tags = {{5, u"Beach"_s, {7, 8}}};
        QCOMPARE(labels.refreshTags(true), 1);
        QCOMPARE(DiscoverStore(store).tagMembersAmong(5, {7, 8}), (QSet<FileId>{7, 8}));
    }

    void anAssignmentQueuedBeforeTheListingStays()
    {
        QTemporaryDir dir;
        MockNextcloud server;
        server.addFile(u"/Photos/a.jpg"_s, 7, 1000);
        server.addFile(u"/Photos/b.jpg"_s, 8, 1000);
        server.tags = {{5, u"Beach"_s, {7}}};
        AccountStore store(dir.filePath(u"library.sqlite"_s));
        store.migrate();
        store.upsert({item(7, u"/Photos/a.jpg"_s), item(8, u"/Photos/b.jpg"_s)});
        DiscoverStore(store).replaceTagsInUse({{5, u"Beach"_s, true, true, true, 1, std::nullopt, {}}});
        DiscoverStore(store).setTagMembers(5, {7});
        // After isDue() looked, before the list of tags arrived.
        server.before = [&](const MockNextcloud::Seen &seen) {
            if (seen.method == "PROPFIND" && seen.path.contains(u"systemtags"_s))
                assign(store, 5, 8);
        };
        const net::LabelsApi api(net::ServerConnection(server.url(), u"alice"_s, u"alice"_s, u"x"_s));
        LabelSync labels(store, api);
        QCOMPARE(labels.refreshTags(true), 0);
        QCOMPARE(DiscoverStore(store).tagMembersAmong(5, {7, 8}), (QSet<FileId>{7, 8}));
    }
};

QTEST_GUILESS_MAIN(TestLabelSync)
#include "test_label_sync.moc"
