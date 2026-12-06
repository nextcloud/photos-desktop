// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "store/AccountStore.h"
#include "store/Outbox.h"
#include "store/UploadQueueStore.h"

#include "ThreadCpuTimer.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace ncp;
using namespace ncp::store;
using namespace Qt::StringLiterals;

static MediaItem item(FileId id, double time, const QString &path, MediaKind kind = MediaKind::Image)
{
    MediaItem m;
    m.fileId = id;
    m.path = path;
    m.name = path.section(u'/', -1);
    m.mimeType = kind == MediaKind::Image ? u"image/jpeg"_s : u"video/mp4"_s;
    m.kind = kind;
    m.etag = u"e"_s + QString::number(id);
    m.capturedAt = time;
    m.modifiedAt = time;
    return m;
}

class TestStore : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void init()
    {
        m_dir = std::make_unique<QTemporaryDir>();
        m_store = std::make_unique<AccountStore>(m_dir->filePath(u"library.sqlite"_s));
        m_store->migrate();
    }

    void upsertAndQuery()
    {
        auto live = item(1, 300, u"/Photos/IMG_1.HEIC"_s);
        live.livePhotoPeer = 2;
        auto motion = item(2, 300, u"/Photos/IMG_1.MOV"_s, MediaKind::Video);
        motion.isLivePhotoVideo = true;
        auto video = item(3, 200, u"/Photos/Trip/clip.mp4"_s, MediaKind::Video);
        auto archived = item(4, 100, u"/.archive/Photos/old.jpg"_s);
        archived.isArchived = true;
        m_store->upsert({live, motion, video, archived});
        QCOMPARE(m_store->count(), 4);

        const auto timeline = m_store->gridItems({});
        QCOMPARE(timeline.size(), size_t(2)); // no Live Photo motion, no archive
        QCOMPARE(timeline[0].fileId, 1);
        QVERIFY(timeline[0].isLivePhoto);
        QVERIFY(timeline[1].isVideo);

        MediaFilter photos;
        photos.kind = MediaFilter::Kind::Photos;
        QCOMPARE(m_store->gridItems(photos).size(), size_t(1));
        MediaFilter archive;
        archive.source = MediaFilter::Source::Archive;
        QCOMPARE(m_store->gridItems(archive).size(), size_t(1));
        MediaFilter folder;
        folder.source = MediaFilter::Source::Folder;
        folder.key = u"/Photos"_s;
        QCOMPARE(m_store->gridItems(folder).size(), size_t(1)); // not the subfolder

        // An update keeps values the server did not send.
        auto again = live;
        again.caption.clear();
        live.caption = u"A beach"_s;
        m_store->upsert({live});
        m_store->upsert({again});
        QCOMPARE(m_store->item(1)->caption, u"A beach"_s);
    }

    void search()
    {
        auto a = item(1, 10, u"/Photos/Rome 2021/IMG_1.jpg"_s);
        a.place = u"Roma"_s;
        auto b = item(2, 20, u"/Photos/Berlin/IMG_2.jpg"_s);
        b.place = u"Berlin"_s;
        m_store->upsert({a, b});
        MediaFilter filter;
        filter.source = MediaFilter::Source::Search;
        filter.key = u"rom"_s;
        auto results = m_store->gridItems(filter);
        QCOMPARE(results.size(), size_t(1));
        QCOMPARE(results[0].fileId, 1);
        filter.key = u"img berl"_s; // all terms
        results = m_store->gridItems(filter);
        QCOMPARE(results.size(), size_t(1));
        QCOMPARE(results[0].fileId, 2);
    }

    void recentlyAdded()
    {
        // Recently Added: by upload time, newest first, only the last 30 days; the modification time stands in for
        // files the server has no upload time for. No Live Photo motion, no archive.
        const double now = double(QDateTime::currentSecsSinceEpoch());
        auto oldPhotoNewUpload = item(1, now - 400 * 86400, u"/Photos/scan-1975.jpg"_s);
        oldPhotoNewUpload.uploadedAt = now - 3600;
        auto newPhotoOldUpload = item(2, now - 40 * 86400, u"/Photos/a.jpg"_s);
        newPhotoOldUpload.uploadedAt = now - 40 * 86400;
        auto noUploadTime = item(3, now - 2 * 86400, u"/Photos/b.jpg"_s); // modifiedAt: two days ago
        auto archived = item(4, now - 100, u"/.archive/Photos/c.jpg"_s);
        archived.isArchived = true;
        archived.uploadedAt = now - 100;
        auto motion = item(5, now - 3600, u"/Photos/scan-1975.MOV"_s, MediaKind::Video);
        motion.isLivePhotoVideo = true;
        motion.uploadedAt = now - 3600;
        m_store->upsert({oldPhotoNewUpload, newPhotoOldUpload, noUploadTime, archived, motion});

        MediaFilter recent;
        recent.source = MediaFilter::Source::Recent;
        const auto rows = m_store->gridItems(recent);
        QCOMPARE(rows.size(), size_t(2));
        QCOMPARE(rows[0].fileId, 1); // uploaded an hour ago, although taken long ago
        QCOMPARE(rows[1].fileId, 3);
        recent.key = u"60"_s; // more days
        QCOMPARE(m_store->gridItems(recent).size(), size_t(3));
    }

    void albumsAndCollectionMedia()
    {
        m_store->upsert({item(1, 10, u"/Photos/a.jpg"_s)});
        Album own;
        own.name = u"Trip"_s;
        own.title = u"Trip"_s;
        own.itemCount = 2;
        m_store->replaceAlbums(AlbumKind::Own, {own});
        auto foreign = item(99, 50, u"photos/alice/sharedalbums/x/99-b.jpg"_s);
        foreign.mountType = MediaItem::collectionChildMountType;
        m_store->replaceAlbumContent(own.id(), {{item(1, 10, u"/Photos/a.jpg"_s), u"1-a.jpg"_s, u"user"_s, u"/Photos/a.jpg"_s},
                                                {foreign, u"99-b.jpg"_s, u"user"_s, {}}});
        MediaFilter filter;
        filter.source = MediaFilter::Source::Album;
        filter.key = own.id();
        const auto content = m_store->gridItems(filter);
        QCOMPARE(content.size(), size_t(2));
        QCOMPARE(content[0].fileId, 99); // newest first
        QCOMPARE(content[0].collectionPath, foreign.path);
        QCOMPARE(m_store->albumChildName(own.id(), 99), u"99-b.jpg"_s);
        m_store->replaceAlbums(AlbumKind::Own, {});
        QVERIFY(!m_store->album(own.id()));
        QCOMPARE(m_store->gridItems(filter).size(), size_t(0)); // album items cascade
    }

    void outboxIsOptimistic()
    {
        m_store->upsert({item(1, 10, u"/Photos/a.jpg"_s), item(2, 20, u"/Photos/b.jpg"_s)});
        PendingOperation favorite;
        favorite.kind = PendingOperation::Kind::Favorite;
        favorite.fileId = 1;
        favorite.path = u"/Photos/a.jpg"_s;
        favorite.payload[u"favorite"_s] = true;
        OutboxQueue::enqueue(*m_store, favorite);
        QVERIFY(m_store->item(1)->isFavorite);
        PendingOperation remove;
        remove.kind = PendingOperation::Kind::Delete;
        remove.fileId = 2;
        remove.path = u"/Photos/b.jpg"_s;
        OutboxQueue::enqueue(*m_store, remove);
        QVERIFY(!m_store->item(2));
        QCOMPARE(m_store->db().scalar(u"SELECT count(*) FROM operation"_s)->toInt(), 2);
        // A sync must not overwrite rows with pending operations.
        auto server = item(1, 10, u"/Photos/a.jpg"_s);
        m_store->upsert({server}, {1});
        QVERIFY(m_store->item(1)->isFavorite);
    }

    void changeNotifications()
    {
        QSignalSpy spy(&ChangeHub::instance(), &ChangeHub::tablesChanged);
        m_store->upsert({item(1, 10, u"/Photos/a.jpg"_s)});
        QVERIFY(spy.count() >= 1);
        const auto tables = spy.last().at(1).value<QSet<QString>>();
        QVERIFY(tables.contains(u"media"_s));
        QVERIFY(!tables.contains(u"searchIndex_data"_s));
    }

    void largeLibraryQuery()
    {
        // SPEC §10: the timeline query over 100 000 items.
        std::vector<MediaItem> items;
        items.reserve(100'000);
        for (int i = 0; i < 100'000; ++i)
            items.push_back(item(i + 1, 1e9 - i * 60, u"/Photos/%1.jpg"_s.arg(i)));
        m_store->upsert(items);
        ThreadCpuTimer timer;
        timer.start();
        const auto rows = m_store->gridItems({});
        const auto elapsed = timer.elapsed();
        qInfo() << "timeline query of 100k items:" << elapsed << "ms";
        QCOMPARE(rows.size(), size_t(100'000));
        QVERIFY(elapsed < 1500);
        MediaFilter search;
        search.source = MediaFilter::Source::Search;
        search.key = u"9999"_s;
        timer.restart();
        const auto found = m_store->gridItems(search);
        qInfo() << "search over 100k items:" << timer.elapsed() << "ms," << found.size() << "results";
        QVERIFY(timer.elapsed() < 300);
        QVERIFY(!found.empty());
    }

    void uploadQueue()
    {
        UploadQueueStore queue(m_store->db());
        QVERIFY(queue.all().empty());
        std::vector<UploadQueueStore::Row> rows(3);
        rows[0].localPath = u"/home/a/IMG_1.jpg"_s;
        rows[0].name = u"IMG_1.jpg"_s;
        rows[0].folder = u"/Photos"_s;
        rows[0].size = 12;
        rows[1].localPath = u"/home/a/Trip/IMG_2.jpg"_s;
        rows[1].name = u"IMG_2.jpg"_s;
        rows[1].folder = u"/Photos/Trip"_s;
        rows[1].albumId = u"own:Trip"_s;
        rows[1].albumTitle = u"Trip"_s;
        rows[2] = rows[0];
        rows[2].localPath = u"/home/a/IMG_3.jpg"_s;
        queue.add(rows);
        QVERIFY(rows[0].id > 0 && rows[1].id > rows[0].id && rows[2].id > rows[1].id);

        // Another connection (the next start) reads them, oldest first.
        AccountStore later(m_store->path());
        UploadQueueStore read(later.db());
        auto all = read.all();
        QCOMPARE(all.size(), size_t(3));
        QCOMPARE(all[0].localPath, u"/home/a/IMG_1.jpg"_s);
        QCOMPARE(all[0].size, 12);
        QVERIFY(all[0].albumId.isEmpty());
        QCOMPARE(all[1].folder, u"/Photos/Trip"_s);
        QCOMPARE(all[1].albumId, u"own:Trip"_s);
        QCOMPARE(all[1].albumTitle, u"Trip"_s);
        QVERIFY(!all[1].failed);

        queue.setFailed(rows[1].id, u"No connection"_s);
        queue.remove({rows[0].id});
        all = read.all();
        QCOMPARE(all.size(), size_t(2));
        QVERIFY(all[0].failed);
        QCOMPARE(all[0].error, u"No connection"_s);
        queue.setWaiting(rows[1].id);
        all = read.all();
        QVERIFY(!all[0].failed);
        QVERIFY(all[0].error.isEmpty());
        queue.remove({rows[1].id, rows[2].id});
        QVERIFY(read.all().empty());
    }

    void migrationFromVersion11()
    {
        // A database of the version before: no upload queue, no 5xx counters on its queued operations.
        auto &db = m_store->db();
        PendingOperation op;
        op.kind = PendingOperation::Kind::AlbumCreate;
        op.payload[u"name"_s] = u"Trip"_s;
        OutboxQueue::enqueue(*m_store, op);
        db.exec(u"DROP TABLE uploadJob"_s);
        db.exec(u"ALTER TABLE operation DROP COLUMN serverErrors"_s);
        db.exec(u"ALTER TABLE operation DROP COLUMN serverErrorSince"_s);
        db.setUserVersion(11);
        m_store->migrate();
        QCOMPARE(db.userVersion(), AccountStore::schemaVersion);
        QVERIFY(AccountStore::schemaVersion >= 12);
        QVERIFY(UploadQueueStore(db).all().empty());
        auto statement = db.prepare(u"SELECT kind, serverErrors, serverErrorSince FROM operation"_s);
        QVERIFY(statement.step());
        QCOMPARE(statement.text(0), u"albumCreate"_s);
        QCOMPARE(statement.integer(1), 0);
        QVERIFY(statement.isNull(2));
    }

    void deleteIndexDoesNotHoldTheWriteLockForLong()
    {
        // Changing the timeline folders empties the index in one write transaction; every other connection's write
        // waits for it, for 5 s at most (the busy timeout). Row by row through the FTS triggers a 100 000-item library
        // took longer than that.
        std::vector<MediaItem> items;
        items.reserve(100'000);
        for (int i = 0; i < 100'000; ++i) {
            auto m = item(i + 1, 1e9 - i * 60, u"/Photos/Trip %1/IMG_%2.jpg"_s.arg(i / 100).arg(i));
            m.place = u"Place %1"_s.arg(i % 500);
            items.push_back(m);
        }
        m_store->upsert(items);
        m_store->setSyncValue(u"initialComplete"_s, u"1"_s);
        m_store->setSyncValue(u"features:kept"_s, u"1"_s);
        QSignalSpy changes(&ChangeHub::instance(), &ChangeHub::tablesChanged);
        ThreadCpuTimer timer;
        timer.start();
        m_store->deleteIndex();
        const auto elapsed = timer.elapsed();
        qInfo() << "deleteIndex of 100k items:" << elapsed << "ms";
        QVERIFY2(elapsed < 400, qPrintable(QString::number(elapsed)));
        QCOMPARE(m_store->count(), 0);
        QVERIFY(!m_store->syncValue(u"initialComplete"_s));
        QCOMPARE(m_store->syncValue(u"features:kept"_s), std::optional(u"1"_s));
        // Observers hear that the media table changed.
        bool mediaChanged = false;
        for (const auto &change : changes)
            mediaChanged = mediaChanged || change.at(1).value<QSet<QString>>().contains(u"media"_s);
        QVERIFY(mediaChanged);
        // The search index is empty, and filled again by what is indexed afterwards.
        MediaFilter search;
        search.source = MediaFilter::Source::Search;
        search.key = u"trip"_s;
        QVERIFY(m_store->gridItems(search).empty());
        m_store->upsert({item(7, 10, u"/Photos/Trip 1/IMG_7.jpg"_s)});
        QCOMPARE(m_store->gridItems(search).size(), size_t(1));
        // A changed and a removed row keep the index right after the rebuild.
        m_store->updatePath(7, u"/Photos/Rome/IMG_7.jpg"_s);
        QVERIFY(m_store->gridItems(search).empty());
        search.key = u"rome"_s;
        QCOMPARE(m_store->gridItems(search).size(), size_t(1));
        m_store->removeItems({7});
        QVERIFY(m_store->gridItems(search).empty());
        QCOMPARE(m_store->db().scalar(u"SELECT count(*) FROM searchIndex"_s).value_or(-1).toInt(), 0);
    }

private:
    std::unique_ptr<QTemporaryDir> m_dir;
    std::unique_ptr<AccountStore> m_store;
};

QTEST_GUILESS_MAIN(TestStore)
#include "test_store.moc"
