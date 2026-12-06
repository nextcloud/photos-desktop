// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The queries the view models ask the store for (they were SQL inside `src/ui`): Clean up's scan, the films' loaders,
// the ambient features' photos, located photos for "Then and now", and the lookups by file id.

#include "core/CleanupScan.h"
#include "store/AccountStore.h"
#include "store/AmbientStore.h"
#include "store/FilmQueries.h"
#include "store/IndexQueries.h"
#include "store/Outbox.h"
#include "store/Readers.h"

#include <QDateTime>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>

using namespace ncp;
using namespace Qt::StringLiterals;

static MediaItem item(FileId id, const QString &path, double time, MediaKind kind = MediaKind::Image)
{
    MediaItem m;
    m.fileId = id;
    m.path = path;
    m.name = path.section(u'/', -1);
    m.mimeType = kind == MediaKind::Video ? u"video/mp4"_s : u"image/jpeg"_s;
    m.kind = kind;
    m.etag = u"e"_s + QString::number(id);
    m.capturedAt = time;
    m.modifiedAt = time;
    m.uploadedAt = time;
    m.size = 1000;
    m.width = 4000;
    m.height = 3000;
    m.permissions.raw = u"RGDNVW"_s;
    return m;
}

class TestIndexQueries : public QObject
{
    Q_OBJECT

    std::unique_ptr<QTemporaryDir> m_dir;
    std::unique_ptr<store::AccountStore> m_store;

    void addFace(const QString &person, qint64 detection, FileId fileId, const QString &box)
    {
        m_store->db().run(u"INSERT OR IGNORE INTO person(name, itemCount) VALUES (?, 0)"_s, {person});
        m_store->db().run(
            u"INSERT INTO personItem(person, detectionId, fileId, childName, box) VALUES (?, ?, ?, ?, ?)"_s,
            {person, detection, fileId, QString::number(fileId), store::sqlNullable(box)});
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

    void threadReaderIsOnePerThreadAndFile()
    {
        m_store->upsert({item(1, u"/Photos/a.jpg"_s, 1000)});
        auto &reader = store::threadReader(m_store->path());
        QCOMPARE(&store::threadReader(m_store->path()), &reader);
        QCOMPARE(reader.count(), 1);
        // Read-only: a write is refused.
        QVERIFY_THROWS_EXCEPTION(store::SqlError, reader.db().run(u"DELETE FROM media"_s));
        store::AccountStore *other = nullptr;
        std::unique_ptr<QThread> thread(QThread::create([&] { other = &store::threadReader(m_store->path()); }));
        thread->start();
        QVERIFY(thread->wait());
        QVERIFY(other && other != &reader);
    }

    void cleanupScan()
    {
        // Two exact copies (same size, second and pixel size); the favourite is kept.
        auto copyA = item(1, u"/Photos/a.jpg"_s, 5000);
        copyA.size = 3'000'000;
        auto copyB = item(2, u"/Photos/copy/a.jpg"_s, 5000);
        copyB.size = 3'000'000;
        copyB.isFavorite = true;
        // The same picture archived does not count.
        auto archived = item(3, u"/.archive/a.jpg"_s, 5000);
        archived.size = 3'000'000;
        archived.isArchived = true;
        auto video = item(4, u"/Photos/long.mp4"_s, 6000, MediaKind::Video);
        video.size = qint64(300) * 1024 * 1024;
        auto smallVideo = item(5, u"/Photos/short.mp4"_s, 6100, MediaKind::Video);
        smallVideo.size = 1024;
        auto screenshot = item(6, u"/Photos/Screenshot 2024-06-14 at 10.00.00.png"_s, 7000);
        screenshot.mimeType = u"image/png"_s;
        screenshot.size = 500'000;
        auto readOnlyVideo = item(7, u"/Shared/big.mp4"_s, 6200, MediaKind::Video);
        readOnlyVideo.size = qint64(400) * 1024 * 1024;
        readOnlyVideo.permissions.raw = u"RG"_s;
        m_store->upsert({copyA, copyB, archived, video, smallVideo, screenshot, readOnlyVideo,
                         item(8, u"/Photos/plain.jpg"_s, 8000)});

        QCOMPARE(store::IndexQueries::duplicateCandidateIds(m_store->db()).size(), 2);
        const auto candidates =
            store::IndexQueries::freeUpCandidateIds(m_store->db(), domain::Cleanup::screenshotLikePatterns());
        QVERIFY(candidates.contains(4) && candidates.contains(5) && candidates.contains(6) && candidates.contains(7));
        QVERIFY(!candidates.contains(8));

        const auto scan = core::CleanupScan::scan(*m_store, 300);
        QCOMPARE(scan.duplicates.size(), size_t(1));
        QCOMPARE(scan.duplicates[0].copies.size(), size_t(2));
        for (const auto &copy : scan.duplicates[0].copies) {
            QCOMPARE(copy.keep, copy.item.fileId == 2);
            QCOMPARE(copy.reason, domain::Duplicates::KeepReason::Favorite);
        }
        QCOMPARE(scan.duplicateCopies, 1);
        QCOMPARE(scan.duplicateBytes, 3'000'000.0);
        // Only what the user may delete; small videos are not suggested.
        QCOMPARE(scan.largeVideos.size(), size_t(1));
        QCOMPARE(scan.largeVideos[0].fileId, FileId(4));
        QCOMPARE(scan.largeVideoBytes, 300.0 * 1024 * 1024);
        QCOMPARE(scan.screenshots.size(), size_t(1));
        QCOMPARE(scan.screenshots[0].fileId, FileId(6));
        QCOMPARE(scan.screenshotBytes, 500'000.0);
        QCOMPARE(scan.totalBytes, 3'000'000.0 + 300.0 * 1024 * 1024 + 500'000.0);

        // The lists are capped, the totals are not.
        const auto capped = core::CleanupScan::scan(*m_store, 0);
        QVERIFY(capped.duplicates.empty() && capped.largeVideos.empty() && capped.screenshots.empty());
        QCOMPARE(capped.totalBytes, scan.totalBytes);
    }

    void filmMemoryShots()
    {
        auto still = item(1, u"/Photos/a.jpg"_s, 3000);
        still.latitude = 41.9;
        still.longitude = 12.5;
        still.place = u"Rome"_s;
        still.isFavorite = true;
        auto video = item(2, u"/Photos/b.mp4"_s, 1000, MediaKind::Video);
        video.duration = 12.5;
        auto odd = item(3, u"/Photos/c.avi"_s, 2000, MediaKind::Video);
        odd.mimeType = u"video/x-msvideo"_s;
        auto live = item(4, u"/Photos/d.heic"_s, 4000);
        live.livePhotoPeer = 5;
        auto motion = item(5, u"/Photos/d.mov"_s, 4000, MediaKind::Video);
        motion.isLivePhotoVideo = true;
        motion.livePhotoPeer = 4;
        auto archived = item(6, u"/.archive/e.jpg"_s, 500);
        archived.isArchived = true;
        m_store->upsert({still, video, odd, live, motion, archived});
        addFace(u"Anna"_s, 1, 1, u"[0.1,0.2,0.3,0.4]"_s);
        addFace(u"Ben"_s, 2, 1, u"[0.5,0.5,0.1,0.1]"_s);
        addFace(u"Ben"_s, 3, 4, QString());

        const auto canPlay = [](const QString &mimeType, const QString &) { return mimeType == u"video/mp4"; };
        const auto loaded = store::FilmQueries::memoryShots(m_store->db(), {1, 2, 3, 4, 5, 6, 99}, canPlay);
        // In the order taken; no archived item, no Live Photo video half.
        QCOMPARE(loaded.shots.size(), size_t(4));
        QCOMPARE(loaded.sources.size(), size_t(4));
        QCOMPARE(loaded.shots[0].fileId, qint64(2));
        QCOMPARE(loaded.shots[0].kind, domain::FilmShot::Kind::Video);
        QCOMPARE(loaded.shots[0].clip, 12.5);
        // A video this platform cannot play is a still of its preview.
        QCOMPARE(loaded.shots[1].fileId, qint64(3));
        QVERIFY(loaded.shots[1].kind != domain::FilmShot::Kind::Video);
        QCOMPARE(loaded.shots[2].fileId, qint64(1));
        QVERIFY(loaded.shots[2].isFavorite);
        QVERIFY(loaded.shots[2].location.has_value());
        QCOMPARE(loaded.shots[2].place, u"Rome"_s);
        QCOMPARE(loaded.shots[2].aspectRatio, 4000.0 / 3000);
        QCOMPARE(loaded.sources[2].etag, u"e1"_s);
        QCOMPARE(loaded.shots[3].kind, domain::FilmShot::Kind::LivePhoto);
        QCOMPARE(loaded.sources[3].livePeer, qint64(5));
        // Face boxes per file (rows without a box are left out).
        QCOMPARE(loaded.faces.value(1).size(), size_t(2));
        QVERIFY(!loaded.faces.contains(4));
        QVERIFY(store::FilmQueries::memoryShots(m_store->db(), {}, canPlay).shots.empty());
        QVERIFY(!store::FilmQueries::boxFromJson(u"[1,2,3]"_s));
        QCOMPARE(store::FilmQueries::boxFromJson(u"[0.1,0.2,0.3,0.4]"_s)->width, 0.3);
    }

    void filmThroughTheYearsAndPeople()
    {
        std::vector<MediaItem> items;
        const double year = 365.25 * 86400;
        for (int i = 0; i < 8; ++i)
            items.push_back(item(10 + i, u"/Photos/p%1.jpg"_s.arg(i), 1'000'000'000 + i * year));
        auto video = item(30, u"/Photos/v.mp4"_s, 1'000'000'000, MediaKind::Video);
        items.push_back(video);
        m_store->upsert(items);
        for (int i = 0; i < 8; ++i)
            addFace(u"Anna"_s, i, 10 + i, i == 3 ? u"[0.4,0.4,0.001,0.001]"_s : u"[0.3,0.2,0.3,0.4]"_s);
        addFace(u"Anna"_s, 100, 30, u"[0.3,0.2,0.3,0.4]"_s);
        addFace(u"17"_s, 200, 10, u"[0.3,0.2,0.3,0.4]"_s);
        for (int i = 0; i < 6; ++i)
            addFace(u"17"_s, 201 + i, 11 + i, QString());
        addFace(u"Ben"_s, 300, 10, QString());

        const auto faces = store::FilmQueries::throughTheYearsFaces(m_store->db(), u"Anna"_s);
        QVERIFY(faces.size() >= 2);
        double last = 0;
        for (const auto &face : faces) {
            QVERIFY(face.fileId != 30); // photos only
            QVERIFY(face.fileId != 13); // a face too small to line up
            QVERIFY(face.face.has_value());
            QVERIFY(face.date >= last); // oldest first
            last = face.date;
            QCOMPARE(face.etag, u"e"_s + QString::number(face.fileId));
        }
        QVERIFY(store::FilmQueries::throughTheYearsFaces(m_store->db(), u"Nobody"_s).empty());

        // Named people with enough photos; Recognize's numbered clusters are left out.
        const auto people = store::FilmQueries::namedPeople(m_store->db());
        QCOMPARE(people.size(), size_t(1));
        QCOMPARE(people[0].name, u"Anna"_s);
        QCOMPARE(people[0].count, 9);
        QCOMPARE(people[0].coverFileId, qint64(0));
        QCOMPARE(store::FilmQueries::namedPeople(m_store->db(), 1).size(), size_t(2));
        QCOMPARE(store::FilmQueries::namedPeople(m_store->db(), 1, 1).size(), size_t(1));
    }

    void filmYearReviewRows()
    {
        auto a = item(1, u"/Photos/a.jpg"_s, 1'700'000'000);
        a.place = u"Lisbon"_s;
        a.placeCountry = u"PT"_s;
        a.isFavorite = true;
        auto v = item(2, u"/Photos/b.mp4"_s, 1'700'000'100, MediaKind::Video);
        auto motion = item(3, u"/Photos/c.mov"_s, 1'700'000'200, MediaKind::Video);
        motion.isLivePhotoVideo = true;
        m_store->upsert({a, v, motion});
        addFace(u"Anna"_s, 1, 1, QString());
        const auto rows = store::FilmQueries::yearReviewRows(m_store->db());
        QCOMPARE(rows.items.size(), size_t(2));
        QCOMPARE(rows.memoryItems.size(), size_t(2));
        const auto &first = rows.items[0].fileId == 1 ? rows.items[0] : rows.items[1];
        const auto &second = rows.items[0].fileId == 1 ? rows.items[1] : rows.items[0];
        QCOMPARE(first.place, u"Lisbon"_s);
        QCOMPARE(first.country, u"PT"_s);
        QCOMPARE(first.people, QStringList{u"Anna"_s});
        QVERIFY(first.isFavorite && !first.isVideo);
        QVERIFY(second.isVideo);
        QCOMPARE(rows.previews.value(1).etag, u"e1"_s);
        QCOMPARE(rows.previews.value(2).mimeType, u"video/mp4"_s);
    }

    void ambientPhotos()
    {
        auto favorite = item(1, u"/Photos/a.jpg"_s, 3000);
        favorite.isFavorite = true;
        auto video = item(2, u"/Photos/b.mp4"_s, 4000, MediaKind::Video);
        video.isFavorite = true;
        auto archived = item(3, u"/.archive/c.jpg"_s, 5000);
        archived.isArchived = true;
        archived.isFavorite = true;
        auto plain = item(4, u"/Photos/d.jpg"_s, 6000);
        plain.blurhash = u"LEHV6nWB2yk8pyo0adR*.7kCMdnj"_s;
        m_store->upsert({favorite, video, archived, plain});

        const auto favorites = store::Ambient::photos(*m_store, u"favorites"_s, {});
        QCOMPARE(favorites.size(), size_t(1));
        QCOMPARE(favorites[0].fileId, FileId(1));
        QCOMPARE(favorites[0].etag, u"e1"_s);
        // The library: stills only, newest first, up to the limit.
        const auto library = store::Ambient::photos(*m_store, u"library"_s, {});
        QCOMPARE(library.size(), size_t(2));
        QCOMPARE(library[0].fileId, FileId(4));
        QCOMPARE(store::Ambient::photos(*m_store, u"library"_s, {}, 1).size(), size_t(1));
        // By id: hidden ones are dropped.
        const auto byId = store::Ambient::photos(*m_store, u"ids"_s, u"1, 2,3"_s);
        QCOMPARE(byId.size(), size_t(1));
        QVERIFY(store::Ambient::photos(*m_store, u"ids"_s, QString()).empty());
        QCOMPARE(store::Ambient::idsWithBlurhash(m_store->db(), {1, 4}), (QSet<FileId>{4}));
    }

    void ambientPhotoOfDay()
    {
        const QDateTime now(QDate(2026, 6, 14), QTime(12, 0));
        auto yearsAgo = item(1, u"/Photos/a.jpg"_s, double(now.addYears(-3).toSecsSinceEpoch()));
        yearsAgo.place = u"Lisbon"_s;
        auto thisYear = item(2, u"/Photos/b.jpg"_s, double(now.addDays(-1).toSecsSinceEpoch()));
        m_store->upsert({yearsAgo, thisYear});
        const auto daily = store::Ambient::photoOfDay(*m_store, double(now.toSecsSinceEpoch()), {});
        QVERIFY(daily.has_value());
        QCOMPARE(daily->photo.fileId, FileId(1));
        QCOMPARE(daily->choice.years, 3);
        QCOMPARE(daily->choice.place, u"Lisbon"_s);
        // Shown lately: not again; nothing else qualifies.
        QVERIFY(!store::Ambient::photoOfDay(*m_store, double(now.toSecsSinceEpoch()), {1}).has_value());
    }

    void locatedItems()
    {
        auto rome = item(1, u"/Photos/a.jpg"_s, 1000);
        rome.latitude = 41.9028;
        rome.longitude = 12.4964;
        rome.place = u"Rome"_s;
        rome.placeCountry = u"IT"_s;
        auto romeToo = item(2, u"/Photos/b.jpg"_s, 2000);
        romeToo.latitude = 41.9029;
        romeToo.longitude = 12.4965;
        auto fiji = item(3, u"/Photos/c.jpg"_s, 3000);
        fiji.latitude = -17.0;
        fiji.longitude = 179.9999;
        auto fijiEast = item(4, u"/Photos/d.jpg"_s, 4000);
        fijiEast.latitude = -17.0;
        fijiEast.longitude = -179.9999;
        auto archived = item(5, u"/.archive/e.jpg"_s, 5000);
        archived.latitude = 41.9028;
        archived.longitude = 12.4964;
        archived.isArchived = true;
        m_store->upsert({rome, romeToo, fiji, fijiEast, archived, item(6, u"/Photos/f.jpg"_s, 6000)});
        auto &db = m_store->db();
        QCOMPARE(store::IndexQueries::locatedItems(db).size(), size_t(4));
        auto idsOf = [](const std::vector<domain::LocatedItem> &items) {
            QSet<qint64> ids;
            for (const auto &located : items)
                ids.insert(located.fileId);
            return ids;
        };
        const auto nearRome = store::IndexQueries::locatedItemsNear(db, {41.9028, 12.4964}, 200);
        QCOMPARE(idsOf(nearRome), (QSet<qint64>{1, 2}));
        for (const auto &located : nearRome) {
            if (located.fileId == 1) {
                QCOMPARE(located.place, u"Rome"_s);
                QCOMPARE(located.countryCode, u"IT"_s);
            }
        }
        // Across the date line.
        QCOMPARE(idsOf(store::IndexQueries::locatedItemsNear(db, {-17.0, 179.9999}, 500)), (QSet<qint64>{3, 4}));
    }

    void lookups()
    {
        auto a = item(1, u"/Photos/a.jpg"_s, 1000);
        a.blurhash = u"LEHV6nWB2yk8pyo0adR*.7kCMdnj"_s;
        auto shared = item(2, u"/Shared/b.jpg"_s, 1500);
        shared.mountType = u"shared"_s;
        auto motion = item(3, u"/Photos/c.mov"_s, 1600, MediaKind::Video);
        motion.isLivePhotoVideo = true;
        m_store->upsert({a, shared, motion, item(4, u"/Photos/d.jpg"_s, 9000)});
        auto &db = m_store->db();
        QCOMPARE(store::IndexQueries::etags(db, {1, 4, 77}), (QHash<FileId, QString>{{1, u"e1"_s}, {4, u"e4"_s}}));
        QVERIFY(store::IndexQueries::etags(db, {}).isEmpty());
        QCOMPARE(store::IndexQueries::blurhashes(db, {1, 4}), (QHash<FileId, QString>{{1, a.blurhash}}));
        QCOMPARE(store::IndexQueries::ownVisibleIdsBetween(db, 900, 2000), (QList<FileId>{1}));

        addFace(u"Anna"_s, 1, 1, u"[0.1,0.1,0.2,0.2]"_s);
        addFace(u"Anna"_s, 2, 1, u"[0.5,0.5,0.4,0.4]"_s); // found twice: the larger face counts
        addFace(u"Anna"_s, 3, 4, u"[1,2,3]"_s);           // not a box
        const auto boxes = store::IndexQueries::personFaceBoxes(db, u"Anna"_s);
        QCOMPARE(boxes.size(), 1);
        QCOMPARE(boxes.value(1), QRectF(0.5, 0.5, 0.4, 0.4));

        store::PendingOperation create;
        create.kind = store::PendingOperation::Kind::AlbumCreate;
        create.payload[u"name"_s] = u"Trip"_s;
        store::OutboxQueue::enqueue(*m_store, create);
        store::PendingOperation add;
        add.kind = store::PendingOperation::Kind::AlbumAdd;
        add.fileId = 1;
        add.path = a.path;
        add.payload[u"albumId"_s] = u"own:Trip"_s;
        store::OutboxQueue::enqueue(*m_store, add);
        QCOMPARE(store::IndexQueries::albumFileIds(db, u"own:Trip"_s), (QList<FileId>{1}));
        QVERIFY(!store::IndexQueries::hasPendingCollaborators(db, u"own:Trip"_s));
        store::PendingOperation share;
        share.kind = store::PendingOperation::Kind::AlbumCollaborators;
        share.payload[u"albumId"_s] = u"own:Trip"_s;
        store::OutboxQueue::enqueue(*m_store, share);
        QVERIFY(store::IndexQueries::hasPendingCollaborators(db, u"own:Trip"_s));
        QVERIFY(!store::IndexQueries::hasPendingCollaborators(db, u"own:Other"_s));
    }
};

QTEST_GUILESS_MAIN(TestIndexQueries)
#include "test_index_queries.moc"
