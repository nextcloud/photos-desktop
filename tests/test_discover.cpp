// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Discover: map clustering (domain), its benchmark, the stores of map/tags/people/folders, the label parsers, and the
// tag operations of the outbox.

#include "domain/MapClusters.h"
#include "net/LabelsApi.h"
#include "store/DiscoverStore.h"
#include "store/Outbox.h"

#include "ThreadCpuTimer.h"

#include <QElapsedTimer>
#include <QFile>
#include <QRandomGenerator>
#include <QTemporaryDir>
#include <QTest>

#include <cmath>

using namespace ncp;
using namespace ncp::domain;
using namespace ncp::store;
using namespace Qt::StringLiterals;

static QByteArray fixture(const char *name)
{
    QFile file(QFINDTESTDATA(QString::fromLatin1("fixtures/") + QString::fromLatin1(name)));
    if (!file.open(QIODevice::ReadOnly))
        qFatal("missing fixture %s", name);
    return file.readAll();
}

static std::vector<GeoPoint> randomPoints(int count, quint32 seed)
{
    QRandomGenerator random(seed);
    std::vector<GeoPoint> points;
    points.reserve(size_t(count));
    // Mostly in a few cities, some spread over the world (as a real library).
    const double cities[][2] = {{52.52, 13.40}, {48.86, 2.35}, {40.71, -74.0}, {35.68, 139.69}, {-33.87, 151.21}};
    for (int i = 0; i < count; ++i) {
        GeoPoint p;
        if (i % 5 == 0) {
            p.latitude = random.bounded(170.0) - 85;
            p.longitude = random.bounded(360.0) - 180;
        } else {
            const auto &c = cities[i % 5];
            p.latitude = c[0] + random.bounded(0.5) - 0.25;
            p.longitude = c[1] + random.bounded(0.5) - 0.25;
        }
        p.timestamp = 1.7e9 + i;
        p.fileId = i + 1;
        points.push_back(p);
    }
    return points;
}

static MediaItem item(FileId id, const QString &path, std::optional<double> lat = {}, std::optional<double> lon = {})
{
    MediaItem m;
    m.fileId = id;
    m.path = path;
    m.name = path.section(u'/', -1);
    m.mimeType = u"image/jpeg"_s;
    m.etag = u"e"_s + QString::number(id);
    m.capturedAt = 1000 + double(id);
    m.modifiedAt = m.capturedAt.value();
    m.latitude = lat;
    m.longitude = lon;
    return m;
}

class TestDiscover : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    // MARK: Domain

    void mercatorRoundTrip()
    {
        for (const double lat : {-80.0, -45.5, 0.0, 12.25, 52.52, 85.0}) {
            QVERIFY(std::abs(MapClusterer::latitudeFromMercator(MapClusterer::mercatorY(lat)) - lat) < 1e-9);
        }
        for (const double lon : {-179.5, -74.0, 0.0, 13.4, 179.9})
            QVERIFY(std::abs(MapClusterer::longitudeFromMercator(MapClusterer::mercatorX(lon)) - lon) < 1e-9);
        QVERIFY(MapClusterer::mercatorY(60) < MapClusterer::mercatorY(0)); // north is up
    }

    void dropsInvalidPoints()
    {
        const MapClusterer clusterer({{0, 0, 1, 1}, {91, 10, 1, 2}, {std::nan(""), 1, 1, 3}, {10, 20, 1, 4}});
        QCOMPARE(clusterer.size(), 1);
        QCOMPARE(clusterer.points().front().fileId, 4);
    }

    void clustersPerZoom()
    {
        // Two groups 1° apart: one marker each when zoomed in, one marker together when zoomed out.
        std::vector<GeoPoint> points;
        for (int i = 0; i < 10; ++i)
            points.push_back({52.5 + i * 1e-4, 13.4, 100.0 + i, i + 1});
        for (int i = 0; i < 5; ++i)
            points.push_back({53.5, 14.4 + i * 1e-4, 200.0 + i, 100 + i});
        const MapClusterer clusterer(points);
        const auto far = clusterer.clusters(2, GeoRegion{});
        QCOMPARE(far.size(), size_t(1));
        QCOMPARE(far[0].count, 15);
        QCOMPARE(clusterer.points()[size_t(far[0].cover)].fileId, 104); // the newest
        const auto near = clusterer.clusters(10, GeoRegion{50, 10, 56, 18});
        QCOMPARE(near.size(), size_t(2));
        QCOMPARE(near[0].count, 10); // largest first
        QCOMPARE(near[1].count, 5);
        // The bounds of a cluster hold exactly its members.
        for (const auto &cluster : near) {
            int inside = 0;
            for (const auto &p : clusterer.points())
                inside += cluster.bounds.contains(p.latitude, p.longitude) ? 1 : 0;
            QCOMPARE(inside, cluster.count);
        }
    }

    void boundsSelectExactlyTheMembers()
    {
        const MapClusterer clusterer(randomPoints(5000, 7));
        for (const double zoom : {3.0, 6.5, 11.0}) {
            const auto clusters = clusterer.clusters(zoom, GeoRegion{});
            int total = 0;
            for (const auto &cluster : clusters) {
                total += cluster.count;
                int inside = 0;
                for (const auto &p : clusterer.points())
                    inside += cluster.bounds.contains(p.latitude, p.longitude) ? 1 : 0;
                QCOMPARE(inside, cluster.count);
            }
            QCOMPARE(total, clusterer.size());
        }
    }

    void markersKeepApart()
    {
        // With a marker size, no two markers are closer than that many pixels (at the integral zoom level).
        const MapClusterer clusterer(randomPoints(5000, 11));
        const double zoom = 9;
        const double scale = 256.0 * std::exp2(zoom);
        const auto clusters = clusterer.clusters(zoom, GeoRegion{}, 96, 62);
        QVERIFY(clusters.size() > 10);
        for (size_t i = 0; i < clusters.size(); ++i) {
            for (size_t j = i + 1; j < clusters.size(); ++j) {
                const double dx = (MapClusterer::mercatorX(clusters[i].longitude) - MapClusterer::mercatorX(clusters[j].longitude)) * scale;
                const double dy = (MapClusterer::mercatorY(clusters[i].latitude) - MapClusterer::mercatorY(clusters[j].latitude)) * scale;
                QVERIFY2(std::max(std::abs(dx), std::abs(dy)) >= 62 - 1e-6, "markers overlap");
            }
        }
    }

    void visibleRegionAndAntimeridian()
    {
        const MapClusterer clusterer({{-17.0, 179.9, 1, 1}, {-17.0, -179.9, 2, 2}, {48.0, 2.0, 3, 3}});
        // A view across the antimeridian (Fiji) sees both Pacific points, not Paris.
        const auto pacific = clusterer.clusters(8, GeoRegion{-20, 178, -14, -178});
        int count = 0;
        for (const auto &c : pacific)
            count += c.count;
        QCOMPARE(count, 2);
        const auto paris = clusterer.clusters(8, GeoRegion{47, 1, 49, 3});
        QCOMPARE(paris.size(), size_t(1));
        QCOMPARE(paris[0].count, 1);
    }

    void coverPrefersPreview()
    {
        GeoPoint noPreview{10, 10, 500, 1};
        noPreview.hasPreview = false;
        const MapClusterer clusterer({noPreview, {10, 10, 100, 2}});
        const auto clusters = clusterer.clusters(3, GeoRegion{});
        QCOMPARE(clusters.size(), size_t(1));
        QCOMPARE(clusterer.points()[size_t(clusters[0].cover)].fileId, 2);
    }

    void clusteringBudget()
    {
        // SPEC §10: < 200 ms per region change for 50 000 geotagged photos.
        const MapClusterer clusterer(randomPoints(50'000, 42));
        ThreadCpuTimer timer;
        timer.start();
        for (const double zoom : {2.0, 5.0, 9.0, 14.0})
            clusterer.clusters(zoom, GeoRegion{});
        const double perCall = double(timer.nsecsElapsed()) / 4e6;
        qInfo("clustering 50 000 points: %.2f ms per call", perCall);
        QVERIFY2(perCall < 200, "clustering over budget");
    }

    void benchmarkClustering_data()
    {
        QTest::addColumn<double>("zoom");
        QTest::newRow("world (zoom 2)") << 2.0;
        QTest::newRow("country (zoom 6)") << 6.0;
        QTest::newRow("city (zoom 12)") << 12.0;
    }

    void benchmarkClustering()
    {
        QFETCH(double, zoom);
        static const MapClusterer clusterer(randomPoints(50'000, 42));
        QBENCHMARK {
            clusterer.clusters(zoom, GeoRegion{});
        }
    }

    // MARK: Store

    void init()
    {
        m_dir = std::make_unique<QTemporaryDir>();
        m_store = std::make_unique<AccountStore>(m_dir->filePath(u"library.sqlite"_s));
        m_store->migrate();
    }

    void mapPointsAndRegionSource()
    {
        auto archived = item(4, u"/.archive/Photos/a.jpg"_s, 52.5, 13.4);
        archived.isArchived = true;
        m_store->upsert({item(1, u"/Photos/a.jpg"_s, 52.5, 13.4), item(2, u"/Photos/b.jpg"_s, 48.8, 2.3),
                         item(3, u"/Photos/c.jpg"_s, 0, 0), item(5, u"/Photos/d.jpg"_s), archived,
                         item(6, u"/Photos/fiji.jpg"_s, -17, 179.5)});
        DiscoverStore discover(*m_store);
        const auto points = discover.mapPoints();
        QCOMPARE(points.points.size(), size_t(3)); // not 0/0, not without GPS, not archived
        QCOMPARE(points.etags.size(), 3);

        MediaFilter region;
        region.source = MediaFilter::Source::Region;
        region.key = DiscoverStore::regionKey({52.5, 13.4, 52.5, 13.4});
        auto items = m_store->gridItems(region);
        QCOMPARE(items.size(), size_t(1));
        QCOMPARE(items[0].fileId, 1);
        region.key = DiscoverStore::regionKey({-90, -180, 90, 180});
        QCOMPARE(m_store->gridItems(region).size(), size_t(3));
        region.key = DiscoverStore::regionKey({-20, 170, 60, -170}); // across the antimeridian
        items = m_store->gridItems(region);
        QCOMPARE(items.size(), size_t(1));
        QCOMPARE(items[0].fileId, 6);
        region.key = u"garbage"_s;
        QCOMPARE(m_store->gridItems(region).size(), size_t(0));
        QCOMPARE(DiscoverStore::regionFromKey(DiscoverStore::regionKey({1.5, -2.25, 3, 4})), (GeoRegion{1.5, -2.25, 3, 4}));
    }

    void tags()
    {
        m_store->upsert({item(1, u"/Photos/a.jpg"_s), item(2, u"/Photos/b.jpg"_s)});
        DiscoverStore discover(*m_store);
        discover.replaceTagsInUse({{10, u"Street"_s, true, true, true, 2, 1, {}}, {11, u"Old"_s, true, true, true, 1, 2, {}}});
        // A file outside the timeline folders comes as collection media.
        discover.setTagMembers(10, {1, 2, 99}, {item(99, u"/Elsewhere/x.jpg"_s)});
        discover.setTagMembers(11, {2});
        MediaFilter tag;
        tag.source = MediaFilter::Source::Tag;
        tag.key = u"10"_s;
        QCOMPARE(m_store->gridItems(tag).size(), size_t(3));
        QVERIFY(AccountStore::tablesFor(tag).contains(u"collectionMedia"_s));
        const auto usage = discover.tagUsage({1, 2});
        QCOMPARE(usage.value(10), 2);
        QCOMPARE(usage.value(11), 1);
        QCOMPARE(discover.tagMembersAmong(11, {1, 2}), (QSet<FileId>{2}));

        // A tag no longer in use loses its members and count but stays for the picker.
        discover.replaceTagsInUse({{10, u"Street"_s, true, true, true, 3, 1, {}}});
        QCOMPARE(discover.tags(true).size(), size_t(1));
        QCOMPARE(discover.tags(false).size(), size_t(2));
        QCOMPARE(discover.tagUsage({2}).value(11), 0);

        // The picker's list does not touch counts.
        discover.mergeTags({{10, u"Street"_s, true, true, true, 0, {}, {}}, {12, u"New"_s, true, true, true, 0, {}, {}}});
        QCOMPARE(discover.storedTagCounts().value(10), 3);
        QCOMPARE(discover.tags(false).size(), size_t(3));
        // The server's whole list: unused tag 11 is gone there, so it goes here; tag 10 is in use and stays.
        discover.mergeTags({{12, u"New"_s, true, true, true, 0, {}, {}}}, true);
        QCOMPARE(discover.tags(false).size(), size_t(2));
        QVERIFY(!discover.storedTagCounts().contains(11));
    }

    void tagOperationsInOutbox()
    {
        m_store->upsert({item(1, u"/Photos/a.jpg"_s)});
        DiscoverStore discover(*m_store);
        discover.mergeTags({{12, u"New"_s, true, true, true, 0, {}, {}}});
        PendingOperation op;
        op.kind = PendingOperation::Kind::TagAssign;
        op.fileId = 1;
        op.payload[u"tagId"_s] = 12;
        op.payload[u"tagName"_s] = u"New"_s;
        OutboxQueue::enqueue(*m_store, op);
        // Optimistic: the tag shows at once.
        QCOMPARE(discover.tagUsage({1}).value(12), 1);
        QCOMPARE(discover.storedTagCounts().value(12), 1);
        QCOMPARE(discover.tags(true).front().coverFileId, std::optional<FileId>(1));
        QCOMPARE(m_store->db().scalar(u"SELECT kind FROM operation"_s)->toString(), u"tagAssign"_s);
        QCOMPARE(PendingOperation::kindFromName(u"tagUnassign"_s), std::optional(PendingOperation::Kind::TagUnassign));
        op.kind = PendingOperation::Kind::TagUnassign;
        OutboxQueue::enqueue(*m_store, op);
        QCOMPARE(discover.tagUsage({1}).value(12), 0);
        QCOMPARE(discover.storedTagCounts().value(12), 0);
    }

    void people()
    {
        m_store->upsert({item(1, u"/Photos/a.jpg"_s), item(2, u"/Photos/b.jpg"_s)});
        DiscoverStore discover(*m_store);
        discover.replacePeople({{u"Anna"_s, 2, 1, QRectF(0.1, 0.2, 0.3, 0.4)}, {u"42"_s, 1, 2, {}}});
        const auto people = discover.people();
        QCOMPARE(people.size(), size_t(2));
        QCOMPARE(people[0].name, u"Anna"_s);
        QVERIFY(people[0].isNamed());
        QVERIFY(!people[1].isNamed());
        QCOMPARE(people[0].coverBox, std::optional(QRectF(0.1, 0.2, 0.3, 0.4)));
        // Two faces of Anna in photo 1 show it once; photo 7 is outside the index.
        discover.setPersonMembers(u"Anna"_s,
                                  {{5, u"5-a.jpg"_s, 1, QRectF(0.5, 0.25, 0.125, 0.25)}, {6, u"6-a.jpg"_s, 1, {}}, {8, u"8-x.jpg"_s, 7, {}}},
                                  {item(7, u"/Other/x.jpg"_s)});
        QVERIFY(discover.peopleWithoutBoxes().isEmpty());
        discover.setPersonMembers(u"42"_s, {{9, u"9-b.jpg"_s, 2, {}}});
        QCOMPARE(discover.peopleWithoutBoxes(), QSet<QString>{u"42"_s});
        // testdata: the face boxes are kept (Through the Years, the films' camera).
        {
            auto boxes = m_store->db().prepare(u"SELECT detectionId, box FROM personItem ORDER BY detectionId"_s);
            QVERIFY(boxes.step());
            QCOMPARE(boxes.text(1), u"[0.5,0.25,0.125,0.25]"_s);
            QVERIFY(boxes.step());
            QVERIFY(boxes.isNull(1));
        }
        MediaFilter person;
        person.source = MediaFilter::Source::Person;
        person.key = u"Anna"_s;
        QCOMPARE(m_store->gridItems(person).size(), size_t(2));
        discover.renamePerson(u"Anna"_s, u"Anna Maria"_s);
        person.key = u"Anna Maria"_s;
        QCOMPARE(m_store->gridItems(person).size(), size_t(2));
        QCOMPARE(discover.storedPersonCounts().value(u"Anna Maria"_s), 2);
        // Gone people take their photos with them.
        discover.replacePeople({{u"42"_s, 1, 2, {}}});
        QCOMPARE(m_store->gridItems(person).size(), size_t(0));
    }

    void memberships()
    {
        m_store->upsert({item(1, u"/Photos/a.jpg"_s), item(2, u"/Photos/b.jpg"_s)});
        DiscoverStore discover(*m_store);
        // Albums: own and shared by title; a public link album is not listed.
        Album trip{AlbumKind::Own, u"Trip"_s, u"Trip"_s};
        Album beach{AlbumKind::Shared, u"Beach (bob)"_s, u"Beach"_s};
        Album link{AlbumKind::PublicLink, u"token"_s, u"Link"_s};
        m_store->replaceAlbums(AlbumKind::Own, {trip});
        m_store->replaceAlbums(AlbumKind::Shared, {beach});
        m_store->replaceAlbums(AlbumKind::PublicLink, {link});
        AccountStore::AlbumChild child{item(1, u"/Photos/a.jpg"_s), u"1-a.jpg"_s, {}, {}};
        m_store->addAlbumItems(trip.id(), {child});
        m_store->addAlbumItems(beach.id(), {child});
        m_store->addAlbumItems(link.id(), {child});
        // People: named first, an unnamed cluster after; two faces of one person count once.
        discover.replacePeople({{u"Zoe"_s, 1, 1, {}}, {u"17"_s, 1, 1, {}}, {u"Anna"_s, 1, 1, {}}, {u"2"_s, 1, 1, {}}});
        discover.setPersonMembers(u"Zoe"_s, {{1, u"1-a.jpg"_s, 1, {}}, {2, u"1-a.jpg"_s, 1, {}}});
        discover.setPersonMembers(u"17"_s, {{3, u"1-a.jpg"_s, 1, {}}});
        discover.setPersonMembers(u"2"_s, {{6, u"1-a.jpg"_s, 1, {}}});
        discover.setPersonMembers(u"Anna"_s, {{4, u"1-a.jpg"_s, 1, {}}, {5, u"2-b.jpg"_s, 2, {}}});
        // Tags: the culling tags are the rating and flag, not tags; invisible tags stay hidden. The server's colour has
        // no '#'.
        discover.replaceTagsInUse({{10, u"street"_s, true, true, true, 1, 1, u"ff0000"_s},
                                   {11, u"Pick"_s, true, true, true, 1, 1, {}},
                                   {12, u"hidden"_s, false, true, true, 1, 1, {}},
                                   {13, u"Old"_s, true, true, true, 1, 2, {}}});
        discover.setTagMembers(10, {1});
        discover.setTagMembers(11, {1});
        discover.setTagMembers(12, {1});
        discover.setTagMembers(13, {2});

        const auto facts = discover.memberships(1);
        QCOMPARE(facts.albums.size(), size_t(2));
        QCOMPARE(facts.albums[0].title, u"Beach"_s);
        QCOMPARE(facts.albums[0].id, beach.id());
        QCOMPARE(facts.albums[1].id, trip.id());
        QCOMPARE(facts.people.size(), size_t(4));
        QCOMPARE(facts.people[0].name, u"Anna"_s);
        QCOMPARE(facts.people[1].name, u"Zoe"_s);
        // Unnamed clusters by number, not as text.
        QCOMPARE(facts.people[2].name, u"2"_s);
        QCOMPARE(facts.people[3].name, u"17"_s);
        QVERIFY(!facts.people[3].isNamed());
        QCOMPARE(facts.tags.size(), size_t(1));
        QCOMPARE(facts.tags[0].id, 10);
        QCOMPARE(facts.tags[0].color, u"ff0000"_s);

        const auto other = discover.memberships(2);
        QVERIFY(other.albums.empty());
        QCOMPARE(other.people.size(), size_t(1));
        QCOMPARE(other.tags.size(), size_t(1));
        QCOMPARE(other.tags[0].name, u"Old"_s);
        QVERIFY(discover.memberships(99).people.empty());
    }

    void folders()
    {
        m_store->upsert({item(1, u"/Photos/2024/a.jpg"_s), item(2, u"/Photos/2024/Trip/b.jpg"_s),
                         item(3, u"/Photos/c.jpg"_s), item(4, u"/Photos/.hidden/d.jpg"_s), item(5, u"/Photos/100%_x/e.jpg"_s)});
        DiscoverStore discover(*m_store);
        const auto stats = discover.folderStats(u"/Photos/2024"_s);
        QCOMPARE(stats.count, 2);
        QCOMPARE(stats.coverFileId, std::optional<FileId>(2)); // the newest
        QCOMPARE(stats.coverEtag, u"e2"_s);
        QCOMPARE(discover.folderStats(u"/Photos/100%_x"_s).count, 1);
        QCOMPARE(discover.folderStats(u"/Photos/100"_s).count, 0);
        QCOMPARE(discover.subfoldersFromIndex(u"/Photos"_s), (QStringList{u"100%_x"_s, u"2024"_s}));
        QCOMPARE(discover.subfoldersFromIndex(u"/Photos/2024"_s), QStringList{u"Trip"_s});
    }

    // MARK: Parsers

    void parsePeople()
    {
        const auto resources = dav::parseMultiStatus(fixture("multistatus-faces.xml"));
        QVERIFY(resources);
        std::vector<net::PersonInfo> people;
        for (size_t i = 1; i < resources->size(); ++i) {
            if (auto person = net::LabelsParser::person((*resources)[i]))
                people.push_back(*person);
        }
        QCOMPARE(people.size(), size_t(2));
        QCOMPARE(people[0].name, u"Anna Maria"_s);
        QCOMPARE(people[0].itemCount, 12);
        QCOMPARE(people[0].coverFileId, std::optional<FileId>(4711));
        QCOMPARE(people[0].coverBox, std::optional(QRectF(0.25, 0.1, 0.15, 0.2)));
        QCOMPARE(people[1].name, u"42"_s);
        QCOMPARE(people[1].coverFileId, std::optional<FileId>(815)); // id as a string
        QVERIFY(!people[1].coverBox);
    }

    void parsePersonPhotos()
    {
        const auto resources = dav::parseMultiStatus(fixture("multistatus-person.xml"));
        QVERIFY(resources);
        net::ServerConnection connection(QUrl(u"https://cloud.example.com"_s), u"alice"_s, u"alice"_s, u"pw"_s);
        std::vector<net::PersonPhoto> photos;
        for (const auto &resource : *resources) {
            if (auto photo = net::LabelsParser::personPhoto(resource, connection))
                photos.push_back(*photo);
        }
        QCOMPARE(photos.size(), size_t(1)); // the collection and the child without a detection id are skipped
        QCOMPARE(photos[0].detectionId, 77);
        QCOMPARE(photos[0].childName, u"77-IMG_0001.jpg"_s);
        QCOMPARE(photos[0].item.fileId, 4711);
        QCOMPARE(photos[0].item.path, u"/Photos/2024/IMG_0001.jpg"_s);
        // testdata: the box of this child's own detection, not of the other face in the photo.
        QCOMPARE(photos[0].box, std::optional(QRectF(0.25, 0.125, 0.375, 0.5)));
    }

    void parseTags()
    {
        const auto resources = dav::parseMultiStatus(fixture("multistatus-tags.xml"));
        QVERIFY(resources);
        std::vector<net::TagInfo> tags;
        for (const auto &resource : *resources) {
            if (auto tag = net::LabelsParser::tag(resource))
                tags.push_back(*tag);
        }
        QCOMPARE(tags.size(), size_t(2)); // not the collection itself
        QCOMPARE(tags[0].id, 11);
        QCOMPARE(tags[0].name, u"Architecture"_s);
        QCOMPARE(tags[0].itemCount, 10);
        QCOMPARE(tags[0].coverFileId, std::optional<FileId>(3137));
        QVERIFY(tags[0].color.isEmpty());
        QCOMPARE(tags[1].name, u"Hidden & fixed"_s);
        QVERIFY(!tags[1].isUserVisible && !tags[1].isUserAssignable && !tags[1].canAssign);
        QCOMPARE(tags[1].color, u"ff0000"_s);
        QCOMPARE(net::LabelsParser::createdTagId("/remote.php/dav/systemtags/27"), std::optional<qint64>(27));
        QVERIFY(!net::LabelsParser::createdTagId("/remote.php/dav/systemtags/"));
    }

    void parseSubfolders()
    {
        const auto resources = dav::parseMultiStatus(fixture("multistatus-folder.xml"));
        QVERIFY(resources);
        net::ServerConnection connection(QUrl(u"https://cloud.example.com"_s), u"alice"_s, u"alice"_s, u"pw"_s);
        const auto folders = net::LabelsParser::subfolders(*resources, connection, u"/Photos"_s, {u"/Photos/Private"_s});
        QCOMPARE(folders.size(), size_t(2)); // no self, no hidden folder, no .nomedia folder, no file
        QCOMPARE(folders[0].name, u"2024 Summer"_s);
        QCOMPARE(folders[0].path, u"/Photos/2024 Summer"_s);
        QCOMPARE(folders[1].name, u"Zebra"_s);
        QCOMPARE(folders[1].etag, u"z"_s);
    }

private:
    std::unique_ptr<QTemporaryDir> m_dir;
    std::unique_ptr<AccountStore> m_store;
};

QTEST_GUILESS_MAIN(TestDiscover)
#include "test_discover.moc"
