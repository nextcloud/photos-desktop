// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "MockNextcloud.h"
#include "store/Outbox.h"
#include "store/OutboxScheduler.h"

#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTemporaryDir>
#include <QTest>

using namespace ncp;
using namespace ncp::store;
using namespace Qt::StringLiterals;
using Entry = OutboxScheduler::Entry;
using ncp::test::MockNextcloud;

namespace {

/// The outbox against the mock server, with the account database it sends from.
struct Fixture
{
    QTemporaryDir dir;
    MockNextcloud server;
    std::unique_ptr<AccountStore> store;
    std::unique_ptr<Outbox> outbox;

    Fixture()
    {
        store = std::make_unique<AccountStore>(dir.filePath(u"library.sqlite"_s));
        store->migrate();
        outbox = std::make_unique<Outbox>(dir.filePath(u"library.sqlite"_s),
                                          net::ServerConnection(server.url(), u"alice"_s, u"alice"_s, u"secret"_s));
    }

    void index(FileId id, const QString &path, const QString &etag)
    {
        MediaItem m;
        m.fileId = id;
        m.path = path;
        m.name = path.section(u'/', -1);
        m.mimeType = u"image/jpeg"_s;
        m.kind = MediaKind::Image;
        m.etag = etag;
        m.capturedAt = 1000;
        store->upsert({m});
    }

    void queue(PendingOperation::Kind kind, FileId fileId, const QString &path, const QString &etag,
               const QJsonObject &payload = {})
    {
        PendingOperation op;
        op.kind = kind;
        op.fileId = fileId;
        op.path = path;
        op.etag = etag;
        op.payload = payload;
        OutboxQueue::enqueue(*store, op);
    }

    void localAlbum(const QString &name)
    {
        store->db().run(u"INSERT INTO album(id, kind, name, title, location, itemCount, lastModified) "
                        u"VALUES (?, 'own', ?, ?, '', 0, 0)"_s,
                        {u"own:"_s + name, name, name});
    }

    struct State
    {
        QString state;
        int attempts = -1;
        int lockedAttempts = -1;
        std::optional<double> nextAttemptAt;
        QString lastError;
    };
    /// The first queued operation; an empty state when the queue is empty (everything sent).
    State first()
    {
        auto statement = store->db().prepare(
            u"SELECT state, attempts, lockedAttempts, nextAttemptAt, lastError FROM operation ORDER BY id LIMIT 1"_s);
        State state;
        if (statement.step())
            state = {statement.text(0), statement.integer(1), statement.integer(2), statement.optReal(3),
                     statement.text(4)};
        return state;
    }
    int serverErrors()
    {
        return store->db().scalar(u"SELECT serverErrors FROM operation ORDER BY id LIMIT 1"_s).value_or(-1).toInt();
    }
    double serverErrorSince()
    {
        return store->db()
            .scalar(u"SELECT serverErrorSince FROM operation ORDER BY id LIMIT 1"_s)
            .value_or(0)
            .toDouble();
    }
    bool sent() { return first().state.isEmpty(); }
    bool failed() { return first().state == u"failed"; }
};

double now()
{
    return double(QDateTime::currentMSecsSinceEpoch()) / 1000.0;
}

} // namespace

class TestOutbox : public QObject
{
    Q_OBJECT

    static Entry file(qint64 id, ncp::FileId fileId, bool due = true)
    {
        Entry e;
        e.id = id;
        e.fileId = fileId;
        e.due = due;
        return e;
    }
    static Entry album(qint64 id, const QString &albumId, bool structural, ncp::FileId fileId = 0)
    {
        Entry e;
        e.id = id;
        e.fileId = fileId;
        e.albums = {albumId};
        e.albumStructural = structural;
        return e;
    }

private Q_SLOTS:
    void upToFiveAtOnce()
    {
        QList<Entry> pending;
        for (int i = 1; i <= 8; ++i)
            pending.append(file(i, 100 + i));
        QCOMPARE(OutboxScheduler::pick(pending, {}), (QList<qint64>{1, 2, 3, 4, 5}));
        // Two in flight leave room for three more.
        QCOMPARE(OutboxScheduler::pick(pending, {1, 2}), (QList<qint64>{3, 4, 5}));
        QVERIFY(OutboxScheduler::pick(pending, {1, 2, 3, 4, 5}).isEmpty());
    }

    void neverTwoForOneFile()
    {
        // Favourite then delete of file 7: the delete waits, other files go ahead.
        const QList<Entry> pending{file(1, 7), file(2, 7), file(3, 8), file(4, 7), file(5, 9)};
        QCOMPARE(OutboxScheduler::pick(pending, {}), (QList<qint64>{1, 3, 5}));
        // While 1 is in flight nothing else for file 7 starts.
        QCOMPARE(OutboxScheduler::pick(pending, {1}), (QList<qint64>{3, 5}));
        // When 1 is done (gone from the queue) 2 is next for the file, still before 4.
        const QList<Entry> after{file(2, 7), file(3, 8), file(4, 7), file(5, 9)};
        QCOMPARE(OutboxScheduler::pick(after, {3}), (QList<qint64>{2, 5}));
    }

    void backingOffFileHoldsBackItsLaterOperations()
    {
        // Operation 1 got a 423 and is not due yet: 2 (same file) must not overtake it; file 9 is not held back.
        const QList<Entry> pending{file(1, 7, false), file(2, 7), file(3, 9)};
        QCOMPARE(OutboxScheduler::pick(pending, {}), (QList<qint64>{3}));
    }

    void albumOrder()
    {
        // Create the album, then add three files: the adds wait for the creation, then go in parallel.
        const QList<Entry> pending{album(1, "own:Trip", true), album(2, "own:Trip", false, 11), album(3, "own:Trip", false, 12),
                                   album(4, "own:Trip", false, 13), file(5, 20)};
        QCOMPARE(OutboxScheduler::pick(pending, {}), (QList<qint64>{1, 5}));
        const QList<Entry> created{album(2, "own:Trip", false, 11), album(3, "own:Trip", false, 12),
                                   album(4, "own:Trip", false, 13), album(6, "own:Trip", true)};
        // A later rename/delete waits for the adds queued before it.
        QCOMPARE(OutboxScheduler::pick(created, {}), (QList<qint64>{2, 3, 4}));
        // Other albums are independent.
        const QList<Entry> two{album(1, "own:A", true), album(2, "own:B", false, 5)};
        QCOMPARE(OutboxScheduler::pick(two, {}), (QList<qint64>{1, 2}));
        // A rename touches the old and the new name.
        Entry rename = album(1, "own:A", true);
        rename.albums.append("own:B");
        const QList<Entry> renamed{rename, album(2, "own:B", false, 5)};
        QCOMPARE(OutboxScheduler::pick(renamed, {}), (QList<qint64>{1}));
    }

    // MARK: - Sending (against the mock server)

    void deleteAfter412IsRefusedAndUndone()
    {
        // Changed on the server since it was indexed (another ETag at the same path): never deleted without the ETag.
        Fixture f;
        const QString serverETag = f.server.addFile(u"/Photos/a.jpg"_s, 7, 1000).etag;
        f.index(7, u"/Photos/a.jpg"_s, u"old"_s);
        f.queue(PendingOperation::Kind::Delete, 7, u"/Photos/a.jpg"_s, u"old"_s);
        QVERIFY(!f.store->item(7)); // removed at once
        f.outbox->run();
        QTRY_VERIFY(f.failed());
        QVERIFY(f.server.files.contains(u"/Photos/a.jpg"_s));
        QCOMPARE(f.server.count("DELETE"), 1);
        QCOMPARE(f.server.requests.first().headers.value("if-match"), QByteArray("\"old\""));
        QVERIFY(serverETag != u"old"_s);
        // Undone: the next sync owes a reconciliation, which brings the file back.
        QCOMPARE(f.store->syncValue(u"reconcileOwed"_s), std::optional(u"1"_s));
    }

    void deleteOfAMovedFileUsesItsCurrentETag()
    {
        // Moved elsewhere on the server, and another file took its old name: the other file is not touched.
        Fixture f;
        f.server.addFile(u"/Photos/a.jpg"_s, 8, 1000);
        const QString current = f.server.addFile(u"/Photos/Trip/a.jpg"_s, 7, 1000).etag;
        f.index(7, u"/Photos/a.jpg"_s, u"old"_s);
        f.queue(PendingOperation::Kind::Delete, 7, u"/Photos/a.jpg"_s, u"old"_s);
        f.outbox->run();
        QTRY_VERIFY(f.sent());
        QVERIFY(f.server.files.contains(u"/Photos/a.jpg"_s));
        QVERIFY(!f.server.files.contains(u"/Photos/Trip/a.jpg"_s));
        QCOMPARE(f.server.count("DELETE"), 2);
        QCOMPARE(f.server.requests.last().headers.value("if-match"), '"' + current.toUtf8() + '"');
    }

    void deleteOfAFileGoneAlreadyIsDone()
    {
        Fixture f;
        f.index(7, u"/Photos/a.jpg"_s, u"e"_s);
        f.queue(PendingOperation::Kind::Delete, 7, u"/Photos/a.jpg"_s, u"e"_s);
        f.outbox->run();
        QTRY_VERIFY(f.sent());
    }

    void moveWhoseAnswerWasLostIsDone()
    {
        // The first attempt moved the file but its answer never arrived: the retry finds it at the destination and
        // does not move the destination onto itself.
        Fixture f;
        f.server.addFile(u"/Photos/Trip/a.jpg"_s, 7, 1000);
        f.index(7, u"/Photos/a.jpg"_s, u"old"_s);
        f.queue(PendingOperation::Kind::Move, 7, u"/Photos/a.jpg"_s, u"old"_s,
                {{u"destination"_s, u"/Photos/Trip/a.jpg"_s}});
        f.outbox->run();
        QTRY_VERIFY(f.sent());
        QCOMPARE(f.server.count("MOVE"), 1);
        QVERIFY(f.server.files.contains(u"/Photos/Trip/a.jpg"_s));
    }

    void moveOntoATakenNameFails()
    {
        Fixture f;
        const QString etag = f.server.addFile(u"/Photos/a.jpg"_s, 7, 1000).etag;
        f.server.addFile(u"/Photos/Trip/a.jpg"_s, 8, 1000);
        f.index(7, u"/Photos/a.jpg"_s, etag);
        f.queue(PendingOperation::Kind::Move, 7, u"/Photos/a.jpg"_s, etag,
                {{u"destination"_s, u"/Photos/Trip/a.jpg"_s}});
        f.outbox->run();
        QTRY_VERIFY(f.failed());
        QCOMPARE(f.server.pathOf(7), std::optional(u"/Photos/a.jpg"_s));
        QCOMPARE(f.server.pathOf(8), std::optional(u"/Photos/Trip/a.jpg"_s));
    }

    void albumAddOfAFileInTheAlbumIsDone()
    {
        Fixture f;
        f.server.addFile(u"/Photos/a.jpg"_s, 7, 1000);
        f.server.albums.insert(u"Trip"_s, {u"a.jpg"_s});
        f.localAlbum(u"Trip"_s);
        f.index(7, u"/Photos/a.jpg"_s, u"e"_s);
        f.queue(PendingOperation::Kind::AlbumAdd, 7, u"/Photos/a.jpg"_s, {},
                {{u"albumId"_s, u"own:Trip"_s}, {u"userPath"_s, u"/Photos/a.jpg"_s}});
        f.outbox->run();
        QTRY_VERIFY(f.sent()); // 409
        // A server that answers COPY onto an existing child with 412 (Overwrite: F) is taken the same way.
        f.server.intercept = [](const MockNextcloud::Seen &seen) -> std::optional<int> {
            return seen.method == "COPY" ? std::optional(412) : std::nullopt;
        };
        f.queue(PendingOperation::Kind::AlbumAdd, 7, u"/Photos/a.jpg"_s, {},
                {{u"albumId"_s, u"own:Trip"_s}, {u"userPath"_s, u"/Photos/a.jpg"_s}});
        f.outbox->run();
        QTRY_VERIFY(f.sent());
    }

    void albumAddOfAMovedFileCopiesFromWhereItIs()
    {
        Fixture f;
        f.server.addFile(u"/Photos/Trip/a.jpg"_s, 7, 1000);
        f.server.albums.insert(u"Trip"_s, {});
        f.localAlbum(u"Trip"_s);
        f.index(7, u"/Photos/a.jpg"_s, u"e"_s);
        f.queue(PendingOperation::Kind::AlbumAdd, 7, u"/Photos/a.jpg"_s, {},
                {{u"albumId"_s, u"own:Trip"_s}, {u"userPath"_s, u"/Photos/a.jpg"_s}});
        f.outbox->run();
        QTRY_VERIFY(f.sent());
        QCOMPARE(f.server.albums.value(u"Trip"_s), QSet<QString>{u"a.jpg"_s});
    }

    void albumRenameWhoseAnswerWasLostIsDone()
    {
        Fixture f;
        f.server.albums.insert(u"New"_s, {});
        f.queue(PendingOperation::Kind::AlbumRename, 0, {}, {},
                {{u"albumId"_s, u"own:Old"_s}, {u"newName"_s, u"New"_s}});
        f.outbox->run();
        QTRY_VERIFY(f.sent());
        // Neither the old nor the new name: refused.
        f.server.albums.clear();
        f.queue(PendingOperation::Kind::AlbumRename, 0, {}, {},
                {{u"albumId"_s, u"own:Old"_s}, {u"newName"_s, u"Other"_s}});
        f.outbox->run();
        QTRY_VERIFY(f.failed());
    }

    void lockedFileIsTriedAgainLaterThenGivenUp()
    {
        Fixture f;
        f.server.addFile(u"/Photos/a.jpg"_s, 7, 1000);
        f.server.intercept = [](const MockNextcloud::Seen &seen) -> std::optional<int> {
            return seen.method == "PROPPATCH" ? std::optional(423) : std::nullopt;
        };
        f.index(7, u"/Photos/a.jpg"_s, u"e"_s);
        f.queue(PendingOperation::Kind::Favorite, 7, u"/Photos/a.jpg"_s, {}, {{u"favorite"_s, true}});
        const double started = now();
        f.outbox->run();
        QTRY_COMPARE(f.first().lockedAttempts, 1);
        QCOMPARE(f.first().state, u"pending"_s);
        QVERIFY(f.first().nextAttemptAt);
        QVERIFY(*f.first().nextAttemptAt >= started + 29);
        // Not due yet: another run does not send it (only this file waits).
        f.outbox->run();
        QTest::qWait(200);
        QCOMPARE(f.server.count("PROPPATCH"), 1);
        // The eighth 423 gives up and undoes the change.
        f.store->db().run(u"UPDATE operation SET lockedAttempts = 7, nextAttemptAt = NULL"_s);
        f.outbox->run();
        QTRY_VERIFY(f.failed());
        QCOMPARE(f.server.count("PROPPATCH"), 2);
        QCOMPARE(f.store->syncValue(u"reconcileOwed"_s), std::optional(u"1"_s));
    }

    void connectionTroubleBacksOffTheWholeQueue()
    {
        Fixture f;
        f.server.addFile(u"/Photos/a.jpg"_s, 7, 1000);
        f.server.intercept = [](const MockNextcloud::Seen &seen) -> std::optional<int> {
            return seen.method == "PROPPATCH" ? std::optional(503) : std::nullopt;
        };
        f.index(7, u"/Photos/a.jpg"_s, u"e"_s);
        f.queue(PendingOperation::Kind::Favorite, 7, u"/Photos/a.jpg"_s, {}, {{u"favorite"_s, true}});
        f.outbox->run();
        QTRY_COMPARE(f.first().attempts, 1);
        QCOMPARE(f.first().state, u"pending"_s); // kept
        // Paused: neither this one nor another file's operation goes out before the back-off ends.
        f.server.addFile(u"/Photos/b.jpg"_s, 8, 1000);
        f.index(8, u"/Photos/b.jpg"_s, u"e"_s);
        f.queue(PendingOperation::Kind::Favorite, 8, u"/Photos/b.jpg"_s, {}, {{u"favorite"_s, true}});
        f.outbox->run();
        QTest::qWait(300);
        QCOMPARE(f.server.count("PROPPATCH"), 1);
        // Back after the pause (2 s for the first step).
        f.server.intercept = {};
        QTRY_VERIFY_WITH_TIMEOUT(f.sent(), 6000);
        QVERIFY(f.server.files.value(u"/Photos/a.jpg"_s).favorite);
        QVERIFY(f.server.files.value(u"/Photos/b.jpg"_s).favorite);
    }

    void serverErrorsAreGivenUpAfterManyAnswersOrALongTime()
    {
        using namespace OutboxScheduler;
        const double t = 1'000'000;
        QVERIFY(!givesUpAfterServerErrors(1, t, t));
        QVERIFY(!givesUpAfterServerErrors(maxServerErrorAttempts - 1, t - 3600, t));
        QVERIFY(givesUpAfterServerErrors(maxServerErrorAttempts, t - 60, t)); // many answers, however fast
        // A long time, but only with a few answers (two answers a week apart are no reason).
        QVERIFY(givesUpAfterServerErrors(minServerErrorAttempts, t - maxServerErrorSeconds, t));
        QVERIFY(!givesUpAfterServerErrors(minServerErrorAttempts - 1, t - 30 * maxServerErrorSeconds, t));
        QVERIFY(!givesUpAfterServerErrors(minServerErrorAttempts, t - maxServerErrorSeconds + 60, t));
    }

    void operationTheServerAlwaysFailsIsGivenUpAndUndone()
    {
        // The server answers 500 for this delete every time: it must not stay pending for ever with the photo hidden.
        Fixture f;
        f.server.addFile(u"/Photos/a.jpg"_s, 7, 1000);
        f.server.intercept = [](const MockNextcloud::Seen &seen) -> std::optional<int> {
            return seen.method == "DELETE" ? std::optional(500) : std::nullopt;
        };
        f.index(7, u"/Photos/a.jpg"_s, f.server.files.value(u"/Photos/a.jpg"_s).etag);
        f.queue(PendingOperation::Kind::Delete, 7, u"/Photos/a.jpg"_s, f.server.files.value(u"/Photos/a.jpg"_s).etag);
        QVERIFY(!f.store->item(7)); // hidden at once
        const double started = now();
        f.outbox->run();
        QTRY_COMPARE(f.serverErrors(), 1);
        QCOMPARE(f.first().state, u"pending"_s); // tried again later
        QVERIFY(f.serverErrorSince() >= started - 1);
        QVERIFY(!f.store->syncValue(u"reconcileOwed"_s));
        // The last answer the limit allows: failed, and undone (the next sync owes a reconciliation, which brings
        // the photo back; a failed operation no longer keeps the sync from restoring it).
        f.store->db().run(u"UPDATE operation SET serverErrors = ?"_s, {OutboxScheduler::maxServerErrorAttempts - 1});
        QTRY_VERIFY_WITH_TIMEOUT(f.failed(), 8000); // after the queue's first back-off step (2 s)
        QCOMPARE(f.serverErrors(), OutboxScheduler::maxServerErrorAttempts);
        QCOMPARE(f.server.count("DELETE"), 2);
        QCOMPARE(f.store->syncValue(u"reconcileOwed"_s), std::optional(u"1"_s));
        QVERIFY(f.server.files.contains(u"/Photos/a.jpg"_s));
        // Retry starts counting again.
        f.server.intercept = [](const MockNextcloud::Seen &seen) -> std::optional<int> {
            return seen.method == "DELETE" ? std::optional(502) : std::nullopt;
        };
        f.outbox->retryFailed();
        QTRY_COMPARE_WITH_TIMEOUT(f.serverErrors(), 1, 15000); // 502 is sent four times by the HTTP client first
        QCOMPARE(f.first().state, u"pending"_s);
    }

    void retryAppliesTheOptimisticChangeAgain()
    {
        // Failed operations are undone (the sync brings the server's state back). Retry put them back to pending
        // without their change: the photo stayed visible while its delete was queued again.
        Fixture f;
        f.server.addFile(u"/Photos/a.jpg"_s, 7, 1000);
        f.server.addFile(u"/Photos/b.jpg"_s, 8, 1000);
        f.server.albums.insert(u"Trip"_s, {});
        bool refuse = true;
        f.server.intercept = [&refuse](const MockNextcloud::Seen &seen) -> std::optional<int> {
            return refuse && (seen.method == "DELETE" || seen.method == "PROPPATCH" || seen.method == "COPY")
                       ? std::optional(403)
                       : std::nullopt;
        };
        const QString etag = f.server.files.value(u"/Photos/a.jpg"_s).etag;
        f.index(7, u"/Photos/a.jpg"_s, etag);
        f.index(8, u"/Photos/b.jpg"_s, u"e8"_s);
        f.localAlbum(u"Trip"_s);
        f.queue(PendingOperation::Kind::Delete, 7, u"/Photos/a.jpg"_s, etag);
        f.queue(PendingOperation::Kind::Favorite, 8, u"/Photos/b.jpg"_s, {}, {{u"favorite"_s, true}});
        f.queue(PendingOperation::Kind::AlbumAdd, 8, u"/Photos/b.jpg"_s, {}, {{u"albumId"_s, u"own:Trip"_s}});
        const auto failedCount = [&f] { return OutboxQueue::failedCount(*f.store); };
        const auto albumCount = [&f] {
            return f.store->db().scalar(u"SELECT itemCount FROM album WHERE id = 'own:Trip'"_s).value_or(-1).toInt();
        };
        const auto members = [&f] {
            return f.store->db()
                .scalar(u"SELECT count(*) FROM albumItem WHERE albumId = 'own:Trip'"_s)
                .value_or(-1)
                .toInt();
        };
        QCOMPARE(albumCount(), 1);
        f.outbox->run();
        QTRY_COMPARE(failedCount(), 3);
        // What the sync and the album refresh do after the undo: the server's state is back.
        f.index(7, u"/Photos/a.jpg"_s, etag);
        f.store->setFavorite({8}, false);
        f.store->replaceAlbumContent(u"own:Trip"_s, {});
        QVERIFY(f.store->item(7));
        QCOMPARE(albumCount(), 0);
        // Retry, with the answers held back until the store was looked at: the changes are applied again together
        // with the operations going back to pending.
        bool looked = false;
        f.server.before = [&](const MockNextcloud::Seen &) {
            if (looked)
                return;
            looked = true;
            QCOMPARE(failedCount(), 0);
            QVERIFY(!f.store->item(7));
            QCOMPARE(f.store->favoriteIds(), QSet<FileId>{8});
            QCOMPARE(members(), 1);
            QCOMPARE(albumCount(), 1);
        };
        refuse = false;
        f.outbox->retryFailed();
        QTRY_VERIFY(f.sent());
        QVERIFY(looked);
        QVERIFY(!f.server.files.contains(u"/Photos/a.jpg"_s));
        QVERIFY(f.server.files.value(u"/Photos/b.jpg"_s).favorite);
        QVERIFY(f.server.albums.value(u"Trip"_s).size() == 1);
        // Applied twice (Retry before the album was read again), the count does not grow.
        PendingOperation again;
        again.kind = PendingOperation::Kind::AlbumAdd;
        again.fileId = 8;
        again.payload = {{u"albumId"_s, u"own:Trip"_s}};
        OutboxQueue::applyOptimistic(*f.store, again);
        QCOMPARE(albumCount(), 1);
        QCOMPARE(members(), 1);
    }

    void serverErrorsForADayAreGivenUp()
    {
        Fixture f;
        f.server.addFile(u"/Photos/a.jpg"_s, 7, 1000);
        f.server.intercept = [](const MockNextcloud::Seen &seen) -> std::optional<int> {
            return seen.method == "PROPPATCH" ? std::optional(500) : std::nullopt;
        };
        f.index(7, u"/Photos/a.jpg"_s, u"e"_s);
        f.queue(PendingOperation::Kind::Favorite, 7, u"/Photos/a.jpg"_s, {}, {{u"favorite"_s, true}});
        // Two answers so far, the first more than a day ago: the third one gives up.
        f.store->db().run(u"UPDATE operation SET serverErrors = 2, serverErrorSince = ?"_s,
                          {now() - OutboxScheduler::maxServerErrorSeconds - 60});
        f.outbox->run();
        QTRY_VERIFY(f.failed());
        QCOMPARE(f.server.count("PROPPATCH"), 1);
    }

    void beingOfflineOrInMaintenanceNeverGivesUp()
    {
        // No server at all (the connection is refused), then a server in maintenance mode (503): both wait for as long
        // as it takes, also for an operation that was close to the limit.
        Fixture f;
        f.index(7, u"/Photos/a.jpg"_s, u"e"_s);
        f.queue(PendingOperation::Kind::Favorite, 7, u"/Photos/a.jpg"_s, {}, {{u"favorite"_s, true}});
        f.store->db().run(u"UPDATE operation SET serverErrors = ?, serverErrorSince = ?"_s,
                          {OutboxScheduler::maxServerErrorAttempts - 1, now() - 30 * 24 * 3600.0});
        {
            QTcpServer closed;
            QVERIFY(closed.listen(QHostAddress::LocalHost));
            const QUrl url(u"http://127.0.0.1:%1"_s.arg(closed.serverPort()));
            closed.close();
            Outbox offline(f.dir.filePath(u"library.sqlite"_s),
                           net::ServerConnection(url, u"alice"_s, u"alice"_s, u"secret"_s));
            offline.run();
            QTRY_COMPARE_WITH_TIMEOUT(f.first().attempts, 1, 30000);
            QCOMPARE(f.first().state, u"pending"_s);
            QCOMPARE(f.serverErrors(), OutboxScheduler::maxServerErrorAttempts - 1);
        }
        f.server.addFile(u"/Photos/a.jpg"_s, 7, 1000);
        f.server.intercept = [](const MockNextcloud::Seen &seen) -> std::optional<int> {
            return seen.method == "PROPPATCH" ? std::optional(503) : std::nullopt;
        };
        f.outbox->run();
        QTRY_COMPARE_WITH_TIMEOUT(f.first().attempts, 2, 30000);
        QCOMPARE(f.first().state, u"pending"_s);
        QCOMPARE(f.serverErrors(), OutboxScheduler::maxServerErrorAttempts - 1);
        QVERIFY(f.store->item(7)->isFavorite); // the optimistic change stays
    }

    void databaseErrorsDoNotLeaveTheSlots()
    {
        // The queue's table cannot be read or written (here: it is gone; in the field a full disk, an I/O error or a
        // database locked for longer than the busy timeout). No slot may throw: an exception that leaves a slot ends
        // the app. The error is reported with the counts known before.
        Fixture f;
        f.server.addFile(u"/Photos/a.jpg"_s, 7, 1000);
        f.server.intercept = [](const MockNextcloud::Seen &seen) -> std::optional<int> {
            return seen.method == "PROPPATCH" ? std::optional(403) : std::nullopt;
        };
        f.index(7, u"/Photos/a.jpg"_s, u"e"_s);
        f.queue(PendingOperation::Kind::Favorite, 7, u"/Photos/a.jpg"_s, {}, {{u"favorite"_s, true}});
        f.outbox->run();
        QTRY_VERIFY(f.failed());
        QSignalSpy states(f.outbox.get(), &Outbox::stateChanged);
        f.store->db().exec(u"ALTER TABLE operation RENAME TO operationGone"_s);
        f.outbox->run();
        f.outbox->retryFailed();
        f.outbox->discardFailed();
        QCOMPARE(states.count(), 3);
        for (const auto &state : states) {
            QCOMPARE(state.at(0).toInt(), 0);
            QCOMPARE(state.at(1).toInt(), 1); // the failed operation is still counted
            QVERIFY(state.at(2).toString().contains(u"operation"_s));
        }
        // Back: everything works as before.
        f.store->db().exec(u"ALTER TABLE operationGone RENAME TO operation"_s);
        f.outbox->discardFailed();
        QCOMPARE(states.last().at(1).toInt(), 0);
    }

    void userConfigIsWrittenInOrder()
    {
        Fixture f;
        f.queue(PendingOperation::Kind::UserConfig, 0, {}, {},
                {{u"key"_s, u"photosLocation"_s}, {u"value"_s, u"/Pictures"_s}});
        f.queue(PendingOperation::Kind::UserConfig, 0, {}, {},
                {{u"key"_s, u"photosSourceFolders"_s}, {u"value"_s, u"[\"/Photos\",\"/Camera\"]"_s}});
        f.queue(PendingOperation::Kind::UserConfig, 0, {}, {},
                {{u"key"_s, u"photosLocation"_s}, {u"value"_s, u"/Uploads"_s}});
        f.outbox->run();
        QTRY_VERIFY(f.sent());
        QCOMPARE(f.server.config.value(u"photosLocation"_s), u"/Uploads"_s); // the later one last
        QCOMPARE(f.server.config.value(u"photosSourceFolders"_s), u"[\"/Photos\",\"/Camera\"]"_s);
        QCOMPARE(f.server.count("PUT", u"/apps/photos/api/v1/config/photosLocation"_s), 2);
        const auto put = f.server.requests.last();
        QCOMPARE(put.headers.value("ocs-apirequest"), QByteArray("true")); // the route's CSRF check
    }

    void refusedUserConfigIsReadAgain()
    {
        Fixture f;
        f.server.intercept = [](const MockNextcloud::Seen &seen) -> std::optional<int> {
            return seen.method == "PUT" ? std::optional(400) : std::nullopt;
        };
        QSignalSpy refused(f.outbox.get(), &Outbox::userConfigRefused);
        f.queue(PendingOperation::Kind::UserConfig, 0, {}, {},
                {{u"key"_s, u"photosLocation"_s}, {u"value"_s, u"/a/../b"_s}});
        f.outbox->run();
        QTRY_VERIFY(f.failed());
        QCOMPARE(refused.count(), 1);
    }
};

QTEST_GUILESS_MAIN(TestOutbox)
#include "test_outbox.moc"
