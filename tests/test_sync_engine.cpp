// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The sync engine (SPEC §5.4) against the in-process server: the initial sync, the incremental sync, the
// reconciliation (full and targeted walks: deletes, moves) with the mass-delete guard, and the outbox's queued changes
// winning over what a walk reads meanwhile.

#include "MockNextcloud.h"
#include "store/Outbox.h"
#include "store/SyncEngine.h"

#include <QDateTime>
#include <QTemporaryDir>
#include <QTest>

using namespace ncp;
using namespace ncp::store;
using namespace Qt::StringLiterals;
using ncp::test::MockNextcloud;
using R = SyncEngine::Reconcile;

namespace {

double now()
{
    return double(QDateTime::currentSecsSinceEpoch());
}

struct Fixture
{
    QTemporaryDir dir;
    MockNextcloud server;
    std::unique_ptr<AccountStore> store;
    std::unique_ptr<SyncEngine> engine;
    SyncStatus last;

    Fixture()
    {
        const QString path = dir.filePath(u"library.sqlite"_s);
        store = std::make_unique<AccountStore>(path);
        store->migrate();
        ServerFeatures features;
        features.imageMimeTypes = {u"image/jpeg"_s};
        features.userConfig.photosSourceFolders = {u"/Photos"_s};
        features.userConfig.photosLocation = u"/Photos"_s;
        engine = std::make_unique<SyncEngine>(path, net::ServerConnection(server.url(), u"alice"_s, u"alice"_s, u"x"_s),
                                              features);
        QObject::connect(engine.get(), &SyncEngine::statusChanged, engine.get(),
                         [this](const SyncStatus &status) { last = status; });
        server.addFolder(u"/Photos"_s);
    }

    /// One sync; true when it ended without an error.
    bool sync(R request)
    {
        engine->sync(int(request));
        return last.state == SyncStatus::State::Idle;
    }
    std::optional<QString> pathOf(FileId id)
    {
        const auto item = store->item(id);
        return item ? std::optional(item->path) : std::nullopt;
    }
};

} // namespace

class TestSyncEngine : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void aPlaceTheStoreDoesNotKnow()
    {
        // A place page opened by name (nextcloudphotos://…/places/Lisbon) before the places were listed: its photos
        // were written for a place without a row, and the page showed "FOREIGN KEY constraint failed".
        Fixture f;
        QStringList errors;
        QObject::connect(f.engine.get(), &SyncEngine::collectionError, f.engine.get(),
                         [&errors](const QString &message) { errors.append(message); });
        MediaItem photo;
        photo.fileId = 7;
        photo.path = u"/Photos/lisbon.jpg"_s;
        photo.name = u"lisbon.jpg"_s;
        photo.mimeType = u"image/jpeg"_s;
        photo.etag = u"e7"_s;
        photo.capturedAt = 1000;
        f.store->replacePlaceContent(u"Lisbon"_s, {photo});
        const auto count = [&f](const QString &sql, const QString &place) {
            return f.store->db().scalar(sql, {place}).value_or(0).toInt();
        };
        QCOMPARE(count(u"SELECT count(*) FROM placeItem WHERE place = ?"_s, u"Lisbon"_s), 1);
        QCOMPARE(count(u"SELECT itemCount FROM place WHERE name = ?"_s, u"Lisbon"_s), 1);
        // Read again: one row, not two.
        f.store->replacePlaceContent(u"Lisbon"_s, {photo});
        QCOMPARE(count(u"SELECT count(*) FROM place WHERE name = ?"_s, u"Lisbon"_s), 1);
        // A name the server does not know either (404): an empty page, nothing written, no error shown.
        f.engine->refreshPlaceContent(u"Nowhereville"_s);
        QCOMPARE(f.server.count("PROPFIND", u"/places/Nowhereville"_s), 1);
        QCOMPARE(errors, QStringList());
        QCOMPARE(count(u"SELECT count(*) FROM place WHERE name = ?"_s, u"Nowhereville"_s), 0);
        QCOMPARE(count(u"SELECT count(*) FROM placeItem WHERE place = ?"_s, u"Nowhereville"_s), 0);
        // A place that is gone from the server loses the photos kept for it.
        f.engine->refreshPlaceContent(u"Lisbon"_s);
        QCOMPARE(errors, QStringList());
        QCOMPARE(count(u"SELECT count(*) FROM placeItem WHERE place = ?"_s, u"Lisbon"_s), 0);
    }

    void initialSyncIndexesEverythingAndWalksOnce()
    {
        Fixture f;
        f.server.addFile(u"/Photos/a.jpg"_s, 1, 1000);
        f.server.addFile(u"/Photos/b.jpg"_s, 2, 2000);
        f.server.addFile(u"/Photos/Trip/c.jpg"_s, 3, 2000); // the same second as b: the boundary page completes it
        f.server.addFile(u"/Other/d.jpg"_s, 4, 3000);       // not a timeline folder
        f.server.files[u"/Photos/a.jpg"_s].favorite = true;
        QVERIFY(f.sync(R::IfDue));
        QCOMPARE(f.store->count(), 3);
        QCOMPARE(f.pathOf(3), std::optional(u"/Photos/Trip/c.jpg"_s));
        QVERIFY(!f.store->item(4));
        QCOMPARE(f.store->favoriteIds(), QSet<FileId>{1});
        QCOMPARE(f.store->syncValue(u"initialComplete"_s), std::optional(u"1"_s));
        // A first full walk follows the initial sync (items without a capture time are only found by it).
        QVERIFY(f.store->syncDouble(u"lastReconcile"_s).value_or(0) > 0);
        QVERIFY(!f.store->syncValue(u"reconcileOwed"_s));
    }

    void incrementalSyncReadsWhatChanged()
    {
        Fixture f;
        f.server.addFile(u"/Photos/a.jpg"_s, 1, 1000);
        f.server.addFile(u"/Photos/b.jpg"_s, 2, 2000);
        QVERIFY(f.sync(R::IfDue));
        const QString before = f.store->item(1)->etag;
        // Edited on the server, and a new upload.
        f.server.touch(u"/Photos/a.jpg"_s, now());
        f.server.addFile(u"/Photos/new.jpg"_s, 5, 1500, now()).uploaded = now();
        const int searches = f.server.count("SEARCH");
        QVERIFY(f.sync(R::IfDue));
        QCOMPARE(f.store->count(), 3);
        QVERIFY(f.store->item(1)->etag != before);
        QCOMPARE(f.store->item(1)->etag, f.server.files.value(u"/Photos/a.jpg"_s).etag);
        // The delta, the recent upload read again for what the server fills in later (its place), the favourites; no
        // walk this soon after the last one (it is owed instead).
        QCOMPARE(f.server.count("SEARCH") - searches, 3);
        QCOMPARE(f.store->syncValue(u"reconcileOwed"_s), std::optional(u"1"_s));
        // Unchanged root ETag: no delta SEARCH at all.
        const int quiet = f.server.count("SEARCH");
        QVERIFY(f.sync(R::IfDue));
        QCOMPARE(f.server.count("SEARCH") - quiet, 1); // the favourites only
    }

    void aFullWalkRemovesDeletedFiles()
    {
        Fixture f;
        f.server.addFile(u"/Photos/a.jpg"_s, 1, 1000);
        f.server.addFile(u"/Photos/b.jpg"_s, 2, 2000);
        f.server.addFile(u"/Photos/c.jpg"_s, 3, 3000);
        QVERIFY(f.sync(R::IfDue));
        f.server.files.remove(u"/Photos/b.jpg"_s);
        QVERIFY(f.sync(R::Now));
        QCOMPARE(f.store->count(), 2);
        QVERIFY(!f.store->item(2));
    }

    void aTargetedWalkFindsMovesAndDeletes()
    {
        Fixture f;
        f.server.addFile(u"/Photos/a.jpg"_s, 1, 1000);
        f.server.addFile(u"/Photos/Trip/b.jpg"_s, 2, 2000);
        f.server.addFile(u"/Photos/Trip/c.jpg"_s, 3, 3000);
        f.server.addFolder(u"/Photos/Other"_s);
        QVERIFY(f.sync(R::IfDue)); // initial sync and the full walk that leaves the folder tree
        // Moved (keeps its modification time: the delta does not see it) and deleted.
        f.server.files.insert(u"/Photos/Other/b.jpg"_s, f.server.files.take(u"/Photos/Trip/b.jpg"_s));
        f.server.files.remove(u"/Photos/Trip/c.jpg"_s);
        const int searches = f.server.count("SEARCH");
        QVERIFY(f.sync(R::Refresh));
        QCOMPARE(f.pathOf(2), std::optional(u"/Photos/Other/b.jpg"_s));
        QVERIFY(!f.store->item(3));
        QCOMPARE(f.pathOf(1), std::optional(u"/Photos/a.jpg"_s));
        // Folder listings, not a SEARCH walk of the whole library: delta, the moved file by id, favourites.
        QVERIFY(f.server.count("PROPFIND") > 0);
        QCOMPARE(f.server.count("SEARCH") - searches, 3);
    }

    void massDeleteIsHeldBackUntilConfirmed()
    {
        Fixture f;
        for (int i = 1; i <= 30; ++i)
            f.server.addFile(u"/Photos/%1.jpg"_s.arg(i), i, 1000 + i);
        QVERIFY(f.sync(R::IfDue));
        QCOMPARE(f.store->count(), 30);
        // Most of the library gone at once (an unmounted storage, a server glitch): nothing removed yet.
        for (int i = 1; i <= 20; ++i)
            f.server.files.remove(u"/Photos/%1.jpg"_s.arg(i));
        QVERIFY(f.sync(R::Now));
        QCOMPARE(f.store->count(), 30);
        QVERIFY(f.store->syncDouble(u"suspectedMassDelete"_s));
        // Too soon for the confirming walk.
        QVERIFY(f.sync(R::Now));
        QCOMPARE(f.store->count(), 30);
        // An hour later the walk sees them missing still, and a sample answers 404: removed.
        f.store->setSyncValue(u"suspectedMassDelete"_s,
                              QString::number(now() - SyncEngine::massDeleteConfirmationDelay - 10, 'f', 0));
        QVERIFY(f.sync(R::Now));
        QCOMPARE(f.store->count(), 10);
        QVERIFY(!f.store->syncDouble(u"suspectedMassDelete"_s));
    }

    void massDeleteThatComesBackIsNotApplied()
    {
        Fixture f;
        for (int i = 1; i <= 30; ++i)
            f.server.addFile(u"/Photos/%1.jpg"_s.arg(i), i, 1000 + i);
        QVERIFY(f.sync(R::IfDue));
        auto saved = f.server.files;
        for (int i = 1; i <= 20; ++i)
            f.server.files.remove(u"/Photos/%1.jpg"_s.arg(i));
        QVERIFY(f.sync(R::Now));
        QVERIFY(f.store->syncDouble(u"suspectedMassDelete"_s));
        // The storage is back before the confirming walk.
        f.server.files = saved;
        f.store->setSyncValue(u"suspectedMassDelete"_s,
                              QString::number(now() - SyncEngine::massDeleteConfirmationDelay - 10, 'f', 0));
        QVERIFY(f.sync(R::Now));
        QCOMPARE(f.store->count(), 30);
        QVERIFY(!f.store->syncDouble(u"suspectedMassDelete"_s));
    }

    void aChangeQueuedDuringTheWalkWins()
    {
        // The user moves a photo while a full walk waits for a page: the page (read before the move reached the
        // server) must not put the old path back.
        Fixture f;
        f.server.addFile(u"/Photos/a.jpg"_s, 1, 1000);
        f.server.addFile(u"/Photos/b.jpg"_s, 2, 2000);
        QVERIFY(f.sync(R::IfDue));
        bool queued = false;
        f.server.before = [&](const MockNextcloud::Seen &seen) {
            if (!queued && seen.method == "SEARCH" && seen.body.contains("<d:nresults>2000</d:nresults>")) {
                queued = true;
                PendingOperation op;
                op.kind = PendingOperation::Kind::Move;
                op.fileId = 1;
                op.path = u"/Photos/a.jpg"_s;
                op.payload = {{u"destination"_s, u"/Photos/Moved/a.jpg"_s}};
                OutboxQueue::enqueue(*f.store, op);
            }
        };
        QVERIFY(f.sync(R::Now));
        QVERIFY(queued);
        QCOMPARE(f.pathOf(1), std::optional(u"/Photos/Moved/a.jpg"_s));
    }

    void databaseErrorsDoNotLeaveTheSlots()
    {
        // The database cannot be read or written (here: tables are gone; in the field a full disk, an I/O error or a
        // database locked for longer than the busy timeout). An exception that leaves a slot ends the app: every slot
        // reports the error instead.
        Fixture f;
        f.server.addFile(u"/Photos/a.jpg"_s, 1, 1000);
        QVERIFY(f.sync(R::IfDue));
        ServerFeatures features;
        features.imageMimeTypes = {u"image/jpeg"_s};
        features.userConfig.photosSourceFolders = {u"/Photos"_s};
        features.enabled = {ServerFeature::PhotosDAV, ServerFeature::Places};
        f.engine->updateFeatures(features);
        f.store->db().run(u"INSERT INTO album(id, kind, name, title, location, itemCount, lastModified) "
                          u"VALUES ('own:Trip', 'own', 'Trip', 'Trip', '', 0, 0)"_s);
        QStringList errors;
        QObject::connect(f.engine.get(), &SyncEngine::collectionError, f.engine.get(),
                         [&](const QString &message) { errors.append(message); });

        // The sync state is gone: the sync fails and says so (publishing the failure reads the sync state too).
        f.store->db().exec(u"ALTER TABLE syncState RENAME TO syncStateGone"_s);
        QVERIFY(!f.sync(R::Now));
        QCOMPARE(f.last.state, SyncStatus::State::Failed);
        QVERIFY(f.last.message.contains(u"syncState"_s));
        QVERIFY(f.last.lastSync > 0); // the time known before stays
        f.engine->refreshAlbums(false);
        f.engine->refreshPlaces(false);
        QCOMPARE(errors.size(), 2);
        f.store->db().exec(u"ALTER TABLE syncStateGone RENAME TO syncState"_s);

        // The album table is gone: reading the album before the request, and removing it after a 404.
        errors.clear();
        f.store->db().exec(u"ALTER TABLE album RENAME TO albumGone"_s);
        f.engine->refreshAlbumContent(u"own:Trip"_s, true);
        QCOMPARE(errors.size(), 1);
        f.store->db().exec(u"ALTER TABLE albumGone RENAME TO album"_s);
        f.server.before = [&](const MockNextcloud::Seen &seen) {
            if (seen.path.startsWith(u"/photos/"_s) &&
                f.store->db().scalar(u"SELECT 1 FROM sqlite_master WHERE name = 'album'"_s))
                f.store->db().exec(u"ALTER TABLE album RENAME TO albumGone"_s);
        };
        f.engine->refreshAlbumContent(u"own:Trip"_s, true); // the server has no such album: 404
        QCOMPARE(errors.size(), 2);
        f.server.before = {};
        f.store->db().exec(u"ALTER TABLE albumGone RENAME TO album"_s);

        // Everything is back: the engine works as before.
        QVERIFY(f.sync(R::Now));
    }
};

QTEST_GUILESS_MAIN(TestSyncEngine)
#include "test_sync_engine.moc"
