// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// d8-quality: the §12 budgets that do not need a window, on one synthetic 100 000-item library (15 years, half of it
// geotagged around 40 cities, 2 % favourites, places named): indexing, the timeline query, grouping and layout, search,
// the memories, map clustering, the cache's importance ranking and eviction plan. Prints one line per step (see
// docs/PERFORMANCE.md). The asserted limits are loose (debug builds on busy CI machines); the budgets are in the doc.

#include "domain/CacheImportance.h"
#include "domain/MapClusters.h"
#include "domain/Memories.h"
#include "domain/Timeline.h"
#include "store/AccountStore.h"
#include "store/CacheImportanceStore.h"
#include "store/DiscoverStore.h"
#include "store/SearchStore.h"

#include <QElapsedTimer>
#include <QTemporaryDir>
#include <QTest>

#include <cmath>

using namespace Qt::StringLiterals;
using namespace ncp;
using namespace ncp::store;

namespace {
struct City
{
    const char16_t *name;
    double latitude, longitude;
};
const City cities[] = {{u"Lisbon", 38.72, -9.14},      {u"Berlin", 52.52, 13.40},   {u"Rome", 41.90, 12.50},
                       {u"Vienna", 48.21, 16.37},      {u"Prague", 50.08, 14.44},   {u"Barcelona", 41.39, 2.17},
                       {u"Paris", 48.86, 2.35},        {u"London", 51.51, -0.13},   {u"Amsterdam", 52.37, 4.90},
                       {u"Kyoto", 35.01, 135.77},      {u"Tokyo", 35.68, 139.69},   {u"Sydney", -33.87, 151.21},
                       {u"New York", 40.71, -74.01},   {u"San Francisco", 37.77, -122.42},
                       {u"Mexico City", 19.43, -99.13}, {u"Rio de Janeiro", -22.91, -43.17},
                       {u"Buenos Aires", -34.60, -58.38}, {u"Cairo", 30.04, 31.24}, {u"Marrakesh", 31.63, -8.01},
                       {u"Cape Town", -33.92, 18.42},  {u"Nairobi", -1.29, 36.82},  {u"Dubai", 25.20, 55.27},
                       {u"Mumbai", 19.08, 72.88},      {u"Hanoi", 21.03, 105.85},   {u"Bangkok", 13.76, 100.50},
                       {u"Singapore", 1.35, 103.82},   {u"Seoul", 37.57, 126.98},   {u"Beijing", 39.90, 116.41},
                       {u"Reykjavik", 64.15, -21.94},  {u"Oslo", 59.91, 10.75},     {u"Stockholm", 59.33, 18.07},
                       {u"Helsinki", 60.17, 24.94},    {u"Warsaw", 52.23, 21.01},   {u"Budapest", 47.50, 19.04},
                       {u"Athens", 37.98, 23.73},      {u"Istanbul", 41.01, 28.98}, {u"Madrid", 40.42, -3.70},
                       {u"Munich", 48.14, 11.58},      {u"Zurich", 47.38, 8.54},    {u"Stuttgart", 48.78, 9.18}};
constexpr int cityCount = int(sizeof(cities) / sizeof(cities[0]));

QString row(const char *what, qint64 ms, const char *budget)
{
    return u"%1 %2 ms   (budget %3)"_s.arg(QString::fromLatin1(what), -44).arg(ms, 6).arg(QString::fromUtf8(budget));
}
} // namespace

class TestPerf : public QObject
{
    Q_OBJECT
    QTemporaryDir m_dir;
    std::unique_ptr<AccountStore> m_store;
    QStringList m_report;

    void note(const char *what, qint64 ms, const char *budget)
    {
        m_report.append(row(what, ms, budget));
        qInfo().noquote() << m_report.last();
    }

private Q_SLOTS:
    void initTestCase()
    {
        // NCP_PERF_SEED_DB=<an account's library.sqlite> seeds a real profile instead, for the measurements in the app
        // (docs/PERFORMANCE.md; tools/perf-link-previews.py then gives the synthetic items pictures).
        const QString seed = qEnvironmentVariable("NCP_PERF_SEED_DB");
        m_store = std::make_unique<AccountStore>(seed.isEmpty() ? m_dir.filePath(u"perf.sqlite"_s) : seed);
        m_store->migrate();
        std::vector<MediaItem> items;
        items.reserve(100'000);
        const double now = QDateTime(QDate(2026, 11, 24), QTime(12, 0), QTimeZone::UTC).toSecsSinceEpoch();
        double t = now;
        for (int i = 0; i < 100'000; ++i) {
            MediaItem item;
            item.fileId = 10'000'000 + i;
            const City &city = cities[(i / 250) % cityCount];
            item.name = u"IMG_%1.JPG"_s.arg(i, 5, 10, QLatin1Char('0'));
            item.path = u"/Photos/%1/%2"_s.arg(QDateTime::fromSecsSinceEpoch(qint64(t)).date().year()).arg(item.name);
            item.etag = u"synthetic"_s;
            item.mimeType = i % 40 == 0 ? u"video/mp4"_s : u"image/jpeg"_s;
            item.kind = i % 40 == 0 ? MediaKind::Video : MediaKind::Image;
            item.width = 4032;
            item.height = i % 3 == 0 ? 4032 : 3024;
            item.capturedAt = t;
            item.modifiedAt = t;
            item.isFavorite = i % 50 == 0;
            if (i % 2 == 0) {
                item.latitude = city.latitude + std::sin(i * 0.37) * 0.05;
                item.longitude = city.longitude + std::cos(i * 0.53) * 0.05;
                item.place = QString::fromUtf16(city.name);
            }
            items.push_back(std::move(item));
            // Bursts within days, quieter weeks between: about 15 years for 100 000 photos.
            t -= i % 25 == 24 ? 86'400.0 * (3 + i % 7) : 300 + (i % 11) * 60;
        }
        QElapsedTimer timer;
        timer.start();
        m_store->upsert(items);
        note("index 100 000 items (upsert, FTS)", timer.elapsed(), "initial index complete < 10 min");
    }

    void timeline()
    {
        QElapsedTimer timer;
        timer.start();
        const auto rows = m_store->gridItems({});
        note("timeline query (gridItems)", timer.elapsed(), "part of cold start < 1.5 s");
        QCOMPARE(rows.size(), size_t(100'000));
        std::vector<double> stamps;
        stamps.reserve(rows.size());
        for (const auto &r : rows)
            stamps.push_back(r.timestamp);
        timer.restart();
        const auto months = domain::Timeline::group(stamps);
        domain::GridLayout layout;
        layout.update(domain::Timeline::sections(months, domain::Granularity::Day), int(stamps.size()), 1600, 8, 2, 44, true);
        note("timeline grouping + layout (day sections)", timer.elapsed(), "part of cold start");
        QVERIFY(layout.contentHeight() > 0);
        QVERIFY(timer.elapsed() < 2000);
    }

    void search()
    {
        QElapsedTimer timer;
        timer.start();
        const auto text = Discover::searchItems(m_store->db(), {domain::SearchFilter::text(u"IMG_0421"_s)});
        note("search: text \"IMG_0421\" (trigram FTS)", timer.elapsed(), "< 100 ms");
        QVERIFY(!text.empty());
        timer.restart();
        const auto place = Discover::searchItems(m_store->db(), {domain::SearchFilter::place(u"Lisbon"_s)});
        note("search: place Lisbon", timer.elapsed(), "< 100 ms");
        QVERIFY(place.size() > 500);
        timer.restart();
        const auto combined = Discover::searchItems(m_store->db(), {domain::SearchFilter::place(u"Kyoto"_s), domain::SearchFilter::favorites()});
        note("search: place Kyoto + favorites", timer.elapsed(), "< 100 ms");
        QVERIFY(timer.elapsed() < 3000);
    }

    void memories()
    {
        QElapsedTimer timer;
        timer.start();
        const auto items = Discover::memoryItems(m_store->db());
        const qint64 read = timer.elapsed();
        const QDateTime now(QDate(2026, 11, 24), QTime(12, 0), QTimeZone::UTC);
        const domain::CalendarContext calendar;
        auto all = domain::Memories::onThisDay(items, now, calendar);
        const qint64 onThisDay = timer.elapsed();
        const auto trips = domain::Memories::trips(items, calendar);
        const qint64 tripsDone = timer.elapsed();
        const auto recap = domain::Memories::yearRecap(items, std::nullopt, calendar);
        note("memories: read 100k rows", read, "-");
        note("memories: on this day", onThisDay - read, "-");
        note("memories: trips", tripsDone - onThisDay, "-");
        note("memories: year recap", timer.elapsed() - tripsDone, "-");
        note("memories: all (on this day, trips, year recap)", timer.elapsed(), "off the GUI thread; < 1 s");
        QVERIFY(!trips.empty());
        QVERIFY(timer.elapsed() < 10'000);
    }

    void mapClustering()
    {
        QElapsedTimer timer;
        timer.start();
        auto points = DiscoverStore(*m_store).mapPoints();
        note("map: read 50 000 geotagged points", timer.elapsed(), "-");
        QCOMPARE(points.points.size(), size_t(50'000));
        timer.restart();
        const domain::MapClusterer clusterer(std::move(points.points));
        note("map: build clusterer (projection)", timer.elapsed(), "-");
        timer.restart();
        const auto world = clusterer.clusters(2, domain::GeoRegion{});
        const qint64 worldMs = timer.elapsed();
        note("map: clusters, world (zoom 2)", worldMs, "< 200 ms per region change");
        timer.restart();
        const auto city = clusterer.clusters(12, domain::GeoRegion{38.6, -9.3, 38.8, -9.0});
        note("map: clusters, Lisbon (zoom 12)", timer.elapsed(), "< 200 ms per region change");
        QVERIFY(!world.empty() && !city.empty());
        QVERIFY(worldMs < 2000);
    }

    void cacheRanking()
    {
        CacheImportanceStore cache(m_store->db());
        QElapsedTimer timer;
        timer.start();
        const auto tiers = cache.tiers(QDateTime(QDate(2026, 11, 24), QTime(12, 0), QTimeZone::UTC));
        note("cache: importance tiers of 100k photos", timer.elapsed(), "< 1 s (Apple §18.2.2)");
        std::vector<domain::CacheEviction::File> files;
        files.reserve(300'000);
        qint64 total = 0;
        for (int i = 0; i < 300'000; ++i) {
            const qint64 id = 10'000'000 + i % 100'000;
            const domain::CachePool pool = i < 100'000 ? domain::CachePool::Thumbnails : i < 200'000 ? domain::CachePool::Thumbnails
                                                                                                    : domain::CachePool::Screen;
            files.push_back({pool == domain::CachePool::Screen ? 136'000 : 11'000, 1'700'000'000 + i, pool, tiers.value(id), false, false});
            total += files.back().size;
        }
        timer.restart();
        const auto plan = domain::CacheEviction::plan(files, domain::CachePoolBudgets(total / 2));
        note("cache: eviction plan, 300 000 files", timer.elapsed(), "-");
        QVERIFY(plan.remaining <= total / 2);
    }

    void cleanupTestCase()
    {
        qInfo().noquote() << "\n" << m_report.join(u'\n');
    }
};

QTEST_GUILESS_MAIN(TestPerf)
#include "test_perf.moc"
