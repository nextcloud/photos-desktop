// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The manual upload queue (`core::Uploads`) with a real session against the in-process server: the queue is kept in
// the account's database and goes on after a restart (SPEC §7.16), failed and missing files stay visible, dropped
// folders are read off the GUI thread.

#include "core/QuitGuard.h"
#include "core/Session.h"
#include "core/Uploads.h"
#include "MockNextcloud.h"
#include "store/UploadQueueStore.h"

#include <QDir>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace ncp;
using namespace Qt::StringLiterals;
using core::Uploads;
using ncp::test::MockNextcloud;

namespace {

struct Fixture
{
    QTemporaryDir dir;
    MockNextcloud server;
    Account account;
    std::unique_ptr<core::Session> session;

    Fixture()
    {
        server.addFolder(u"/Photos"_s);
        account.serverUrl = server.url().toString();
        account.userId = u"alice"_s;
        account.loginName = u"alice"_s;
        open();
    }

    /// A session of the account, as after a start of the app (the one before is closed first).
    void open()
    {
        session.reset();
        session =
            std::make_unique<core::Session>(account, u"secret"_s, dir.filePath(u"data"_s), dir.filePath(u"cache"_s));
    }

    QString file(const QString &relative)
    {
        const QString path = dir.filePath(u"local/"_s + relative);
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile out(path);
        if (out.open(QIODevice::WriteOnly))
            out.write("photo " + relative.toUtf8());
        return path;
    }

    std::vector<store::UploadQueueStore::Row> rows() { return store::UploadQueueStore(session->store().db()).all(); }
    int operations(const QString &kind)
    {
        return session->store()
            .db()
            .scalar(u"SELECT count(*) FROM operation WHERE kind = ?"_s, {kind})
            .value_or(0)
            .toInt();
    }
};

int stateOf(const Uploads &uploads, int row)
{
    return uploads.data(uploads.index(row), Uploads::StateRole).toInt();
}
QString textOf(const Uploads &uploads, int row, int role)
{
    return uploads.data(uploads.index(row), role).toString();
}

} // namespace

class TestUploadQueue : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void queueSurvivesARestart()
    {
        Fixture f;
        f.server.albums.insert(u"Trip"_s, {});
        f.session->store().db().run(u"INSERT INTO album(id, kind, name, title, location, itemCount, lastModified) "
                                    u"VALUES ('own:Trip', 'own', 'Trip', 'Trip', '', 0, 0)"_s);
        const QString a = f.file(u"a.jpg"_s);
        const QString b = f.file(u"b.jpg"_s);
        {
            // Queued, and the app quits before anything was sent (the server gets no chance to answer: it lives on
            // this thread and no event runs before the quit).
            Uploads uploads(nullptr);
            uploads.setSession(f.session.get());
            QCOMPARE(uploads.upload({a, b}, u"own:Trip"_s), 2);
            QVERIFY(uploads.running());
            QCOMPARE(f.rows().size(), size_t(2));
        }
        QVERIFY(!f.server.files.contains(u"/Photos/a.jpg"_s));
        const auto rows = f.rows();
        QCOMPARE(rows.size(), size_t(2)); // the quit took nothing out of the queue
        QCOMPARE(rows[0].localPath, a);
        QCOMPARE(rows[0].folder, u"/Photos"_s);
        QCOMPARE(rows[0].albumId, u"own:Trip"_s);
        QVERIFY(!rows[0].failed);

        // The next start: the account's session opens, the uploads are back in the list and go on.
        f.open();
        Uploads uploads(nullptr);
        QSignalSpy uploaded(&uploads, &Uploads::uploaded);
        uploads.setSession(f.session.get());
        QCOMPARE(uploads.count(), 2);
        QCOMPARE(textOf(uploads, 0, Uploads::NameRole), u"a.jpg"_s);
        QCOMPARE(textOf(uploads, 1, Uploads::AlbumTitleRole), u"Trip"_s);
        QVERIFY(uploads.running());
        QTRY_VERIFY_WITH_TIMEOUT(!uploads.running(), 20000);
        QCOMPARE(stateOf(uploads, 0), int(Uploads::Done));
        QCOMPARE(stateOf(uploads, 1), int(Uploads::Done));
        QCOMPARE(uploaded.count(), 2);
        QVERIFY(f.server.files.contains(u"/Photos/a.jpg"_s));
        QVERIFY(f.server.files.contains(u"/Photos/b.jpg"_s));
        // Sent: out of the queue; their "add to album" is in the outbox.
        QVERIFY(f.rows().empty());
        QCOMPARE(f.operations(u"albumAdd"_s), 2);
        // Opening the session again brings nothing back.
        uploads.setSession(f.session.get());
        QCOMPARE(uploads.count(), 2);
        QVERIFY(!uploads.running());
    }

    void aFileThatIsGoneAfterTheRestartIsAFailedJob()
    {
        Fixture f;
        const QString a = f.file(u"a.jpg"_s);
        const QString b = f.file(u"b.jpg"_s);
        {
            Uploads uploads(nullptr);
            uploads.setSession(f.session.get());
            QCOMPARE(uploads.upload({a, b}), 2);
        }
        QVERIFY(QFile::remove(a));
        f.open();
        {
            Uploads uploads(nullptr);
            uploads.setSession(f.session.get());
            QCOMPARE(uploads.count(), 2);
            QCOMPARE(stateOf(uploads, 0), int(Uploads::Failed));
            QVERIFY(!textOf(uploads, 0, Uploads::ErrorRole).isEmpty());
            QTRY_VERIFY_WITH_TIMEOUT(!uploads.running(), 20000);
            QCOMPARE(stateOf(uploads, 1), int(Uploads::Done));
            QCOMPARE(uploads.failedCount(), 1);
        }
        QVERIFY(f.server.files.contains(u"/Photos/b.jpg"_s));
        // The failed one is still there after another start, with its message, until the user clears it.
        f.open();
        Uploads uploads(nullptr);
        uploads.setSession(f.session.get());
        QCOMPARE(uploads.count(), 1);
        QCOMPARE(stateOf(uploads, 0), int(Uploads::Failed));
        QVERIFY(!textOf(uploads, 0, Uploads::ErrorRole).isEmpty());
        uploads.clearFinished();
        QCOMPARE(uploads.count(), 0);
        QVERIFY(f.rows().empty());
    }

    void aFailedUploadStaysForRetryAcrossRestarts()
    {
        Fixture f;
        f.server.intercept = [](const MockNextcloud::Seen &seen) -> std::optional<int> {
            return seen.method == "PUT" ? std::optional(403) : std::nullopt;
        };
        const QString a = f.file(u"a.jpg"_s);
        {
            Uploads uploads(nullptr);
            uploads.setSession(f.session.get());
            QCOMPARE(uploads.upload({a}), 1);
            QTRY_VERIFY_WITH_TIMEOUT(!uploads.running(), 20000);
            QCOMPARE(stateOf(uploads, 0), int(Uploads::Failed));
        }
        QCOMPARE(f.rows().size(), size_t(1));
        QVERIFY(f.rows()[0].failed);
        QVERIFY(!f.rows()[0].error.isEmpty());

        f.open();
        f.server.intercept = {};
        Uploads uploads(nullptr);
        uploads.setSession(f.session.get());
        QCOMPARE(uploads.count(), 1);
        QCOMPARE(stateOf(uploads, 0), int(Uploads::Failed)); // not sent again on its own
        QCOMPARE(textOf(uploads, 0, Uploads::ErrorRole), f.rows()[0].error);
        QVERIFY(!uploads.running());
        uploads.retry(0);
        QVERIFY(!f.rows()[0].failed);
        QTRY_VERIFY_WITH_TIMEOUT(!uploads.running(), 20000);
        QCOMPARE(stateOf(uploads, 0), int(Uploads::Done));
        QVERIFY(f.server.files.contains(u"/Photos/a.jpg"_s));
        QVERIFY(f.rows().empty());
    }

    void whatTheUserCancelsLeavesTheQueue()
    {
        Fixture f;
        const QString a = f.file(u"a.jpg"_s);
        const QString b = f.file(u"b.jpg"_s);
        Uploads uploads(nullptr);
        uploads.setSession(f.session.get());
        QCOMPARE(uploads.upload({a, b}), 2);
        uploads.cancel(1); // waiting
        QCOMPARE(stateOf(uploads, 1), int(Uploads::Cancelled));
        QCOMPARE(f.rows().size(), size_t(1));
        uploads.cancel(0); // being sent: the worker reports the cancel
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(uploads, 0), int(Uploads::Cancelled), 20000);
        QVERIFY(f.rows().empty());
        QVERIFY(!f.server.files.contains(u"/Photos/a.jpg"_s));
        // Retry puts it back into the queue and sends it.
        uploads.retry(1);
        QCOMPARE(f.rows().size(), size_t(1));
        QCOMPARE(f.rows()[0].localPath, b);
        QTRY_VERIFY_WITH_TIMEOUT(!uploads.running(), 20000);
        QCOMPARE(stateOf(uploads, 1), int(Uploads::Done));
        QVERIFY(f.server.files.contains(u"/Photos/b.jpg"_s));
        QVERIFY(f.rows().empty());
    }

    void aDroppedFolderIsReadOffTheGuiThread()
    {
        Fixture f;
        f.file(u"Trip/Day 2/c.jpg"_s);
        f.file(u"Trip/Day 1/b.jpg"_s);
        const QString a = f.file(u"Trip/a.jpg"_s);
        f.file(u"Trip/notes.txt"_s);
        Uploads uploads(nullptr);
        uploads.setSession(f.session.get());
        QStringList messages;
        connect(&uploads, &Uploads::message, this, [&](const QString &text) { messages.append(text); });
        QSignalSpy quit(&uploads, &Uploads::quitConfirmationRequested);
        // The call comes back before the folder was walked: nothing is listed yet, the queue says it is preparing.
        QCOMPARE(uploads.upload({f.dir.filePath(u"local/Trip"_s), a}), 0);
        QVERIFY(uploads.preparing());
        QVERIFY(uploads.running());
        QCOMPARE(uploads.count(), 0);
        QVERIFY(!uploads.summary().isEmpty());
        // Quitting now asks first.
        uploads.requestQuit();
        QCOMPARE(quit.count(), 1);
        // The question names what runs; other services add theirs (the backup, an import), and one that is gone or
        // idle adds nothing.
        const QString uploadsText = quit.first().first().toString();
        QVERIFY(uploadsText.startsWith(u"Uploads are still running."_s));
        QCOMPARE(uploads.quitQuestion(), uploadsText);
        {
            QObject backup;
            bool backupRunning = true;
            core::QuitGuard::add(
                &backup, [&backupRunning] { return backupRunning ? u"A backup is still running."_s : QString(); });
            QCOMPARE(uploads.quitQuestion(), uploadsText + u" A backup is still running."_s);
            uploads.requestQuit();
            QCOMPARE(quit.count(), 2);
            QCOMPARE(quit.last().first().toString(), uploadsText + u" A backup is still running."_s);
            backupRunning = false;
            QCOMPARE(core::QuitGuard::reasons(), QStringList{uploadsText});
            backupRunning = true;
        }
        QCOMPARE(uploads.quitQuestion(), uploadsText);
        QTRY_VERIFY_WITH_TIMEOUT(!uploads.preparing(), 20000);
        // Each file once (a.jpg was named twice), folders in name order, below the folder's name.
        QCOMPARE(uploads.count(), 3);
        QCOMPARE(textOf(uploads, 0, Uploads::NameRole), u"a.jpg"_s);
        QCOMPARE(textOf(uploads, 0, Uploads::FolderRole), u"/Photos/Trip"_s);
        QCOMPARE(textOf(uploads, 1, Uploads::FolderRole), u"/Photos/Trip/Day 1"_s);
        QCOMPARE(textOf(uploads, 2, Uploads::FolderRole), u"/Photos/Trip/Day 2"_s);
        QCOMPARE(messages.size(), 1); // "Uploading 3 items…"
        QVERIFY(messages.first().contains(u"3"_s));
        QCOMPARE(f.rows().size(), size_t(3));
        QTRY_VERIFY_WITH_TIMEOUT(!uploads.running(), 30000);
        QVERIFY(f.server.files.contains(u"/Photos/Trip/Day 2/c.jpg"_s));
        // Files only are queued at once (callers show their number).
        QCOMPARE(uploads.upload({f.file(u"d.jpg"_s)}), 1);
        QVERIFY(!uploads.preparing());
        QTRY_VERIFY_WITH_TIMEOUT(!uploads.running(), 20000);
    }

    void uploadsGoOnWhenTheQueueCannotBeStored()
    {
        // Another connection holds the write lock for longer than the busy timeout: the upload is not stored for a
        // restart, the user is told, and it is sent all the same.
        Fixture f;
        store::AccountStore blocker(f.session->databasePath());
        f.session->store().db().exec(u"PRAGMA busy_timeout = 20"_s);
        Uploads uploads(nullptr);
        uploads.setSession(f.session.get());
        QStringList messages;
        connect(&uploads, &Uploads::message, this, [&](const QString &text) { messages.append(text); });
        blocker.db().exec(u"BEGIN IMMEDIATE"_s);
        QCOMPARE(uploads.upload({f.file(u"a.jpg"_s)}), 1);
        QCOMPARE(messages.size(), 1);
        QCOMPARE(uploads.upload({f.file(u"b.jpg"_s)}), 1);
        uploads.cancel(1); // waiting: leaving the queue fails too, the list is right all the same
        QCOMPARE(stateOf(uploads, 1), int(Uploads::Cancelled));
        QTRY_VERIFY_WITH_TIMEOUT(!uploads.running(), 20000);
        blocker.db().exec(u"ROLLBACK"_s);
        QCOMPARE(stateOf(uploads, 0), int(Uploads::Done));
        QVERIFY(f.server.files.contains(u"/Photos/a.jpg"_s));
        QVERIFY(f.rows().empty());
    }

    void uploadsAskedForWhileSignedOutSurviveARestart()
    {
        // Nobody is signed in: what is dropped on the window waits for an account. It waited in memory only, so a
        // restart before the sign-in lost it.
        Fixture f;
        const QString a = f.file(u"a.jpg"_s);
        const QString b = f.file(u"b.jpg"_s);
        const QString c = f.file(u"c.jpg"_s);
        const QString storage = f.dir.filePath(u"app/pending-uploads.json"_s);
        {
            Uploads uploads(nullptr);
            uploads.setPendingStorage(storage);
            QCOMPARE(uploads.pendingRequestCount(), 0);
            QVERIFY(!QFile::exists(storage));
            QCOMPARE(uploads.upload({a, QUrl::fromLocalFile(b)}), 0);
            QCOMPARE(uploads.uploadToAlbumNamed({c}, u"Trip"_s), 0);
            QCOMPARE(uploads.pendingRequestCount(), 2);
            QVERIFY(QFile::exists(storage));
            QCOMPARE(uploads.count(), 0);
        }
        // The next start: one of the files is gone meanwhile.
        QVERIFY(QFile::remove(b));
        {
            Uploads uploads(nullptr);
            QStringList messages;
            connect(&uploads, &Uploads::message, this, [&](const QString &text) { messages.append(text); });
            uploads.setPendingStorage(storage);
            QCOMPARE(uploads.pendingRequestCount(), 2);
            QTRY_COMPARE(messages.size(), 1);
            QVERIFY2(messages.first().contains(u"no longer on this computer"_s), qPrintable(messages.first()));
        }
        // A request whose files are all gone is not kept.
        QVERIFY(QFile::remove(c));
        Uploads uploads(nullptr);
        uploads.setPendingStorage(storage);
        QCOMPARE(uploads.pendingRequestCount(), 1);
        // Signed in: it is sent, and nothing waits any more.
        uploads.setSession(f.session.get());
        QTRY_COMPARE(uploads.count(), 1);
        QCOMPARE(textOf(uploads, 0, Uploads::NameRole), u"a.jpg"_s);
        QCOMPARE(uploads.pendingRequestCount(), 0);
        QVERIFY(!QFile::exists(storage));
        QTRY_VERIFY_WITH_TIMEOUT(f.server.files.contains(u"/Photos/a.jpg"_s), 20000);
    }
};

QTEST_GUILESS_MAIN(TestUploadQueue)
#include "test_upload_queue.moc"
