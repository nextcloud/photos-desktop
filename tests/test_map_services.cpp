// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The travel globe's requests to other servers (core/MapServices.h) against a scripted local server: map tiles are
// asked for once and kept; the country lookup keeps to Nominatim's usage policy (one request at a time, at least a
// second apart, the app's User-Agent, answers cached, a limit per run).

#include "core/MapServices.h"
#include "TinyHttpServer.h"

#include <QBuffer>
#include <QSettings>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QUrlQuery>

using namespace ncp;
using namespace Qt::StringLiterals;
using core::CountryLookup;
using core::MapTileMosaic;
using test::TinyHttpServer;

namespace {
QByteArray png(const QColor &color)
{
    QImage image(MapTileMosaic::tileSize, MapTileMosaic::tileSize, QImage::Format_RGB32);
    image.fill(color);
    QByteArray data;
    QBuffer buffer(&data);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    return data;
}
} // namespace

class TestMapServices : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(u"ncp-test"_s);
        QCoreApplication::setApplicationName(u"test_map_services"_s);
    }
    void init() { QSettings().remove(u"globe"_s); }
    void cleanupTestCase() { QSettings().remove(u"globe"_s); }

    void tilesAreAskedForOnceAndKept()
    {
        TinyHttpServer server;
        bool down = false;
        server.handler = [&](const TinyHttpServer::Seen &seen) -> std::optional<TinyHttpServer::Answer> {
            // Zoom 1: four tiles; the one at 1/1 is not there.
            if (down || seen.target == "/tiles/1/1/1.png")
                return TinyHttpServer::Answer{404, {}, {}};
            return TinyHttpServer::Answer{
                200, png(seen.target == "/tiles/1/0/0.png" ? Qt::red : Qt::green), {{"Content-Type", "image/png"}}};
        };
        QTemporaryDir cache;
        const QString pattern = server.url().toString() + u"/tiles/{z}/{x}/{y}.png"_s; // as typed in Settings
        MapTileMosaic tiles;
        QSignalSpy loaded(&tiles, &MapTileMosaic::loaded);
        tiles.load(pattern, 1, cache.filePath(u"osm"_s));
        QVERIFY(tiles.loading());
        QTRY_COMPARE(loaded.count(), 1);
        QVERIFY(!tiles.loading());
        QCOMPARE(server.count("/tiles/1/"), 4);
        QCOMPARE(loaded.first().at(1).toInt(), 1);
        const QImage mosaic = loaded.first().at(0).value<QImage>();
        QCOMPARE(mosaic.size(), QSize(512, 512));
        QCOMPARE(mosaic.pixelColor(10, 10), QColor(Qt::red));        // 0/0
        QCOMPARE(mosaic.pixelColor(300, 10), QColor(Qt::green));     // 1/0
        QCOMPARE(mosaic.pixelColor(300, 300), QColor(u"#aad3df"_s)); // missing: water
        // The tile usage policy: a User-Agent that names the app, and no credentials for a foreign server.
        for (const auto &seen : std::as_const(server.requests)) {
            QVERIFY2(seen.headers.value("user-agent").contains("Nextcloud"),
                     seen.headers.value("user-agent").constData());
            QVERIFY(!seen.headers.contains("authorization"));
        }
        // Again, the server gone: the three kept tiles come from the folder, only the missing one is asked for.
        down = true;
        server.requests.clear();
        tiles.load(pattern, 1, cache.filePath(u"osm"_s));
        QTRY_COMPARE(loaded.count(), 2);
        QCOMPARE(server.count(), 1);
        QCOMPARE(server.requests.first().target, QByteArray("/tiles/1/1/1.png"));
        QCOMPARE(loaded.last().at(0).value<QImage>().pixelColor(10, 300), QColor(Qt::green)); // 0/1
        // Everything kept: no request at all, and still an answer.
        QVERIFY(QImage(MapTileMosaic::tileSize, MapTileMosaic::tileSize, QImage::Format_RGB32)
                    .save(cache.filePath(u"osm/1-1-1.png"_s)));
        server.requests.clear();
        tiles.load(pattern, 1, cache.filePath(u"osm"_s));
        QTRY_COMPARE(loaded.count(), 3);
        QCOMPARE(server.count(), 0);
        QCOMPARE(loaded.last().at(1).toInt(), 0);
    }

    void countriesByNominatimsRules()
    {
        TinyHttpServer server;
        server.handler = [&](const TinyHttpServer::Seen &seen) -> std::optional<TinyHttpServer::Answer> {
            const QUrlQuery query(QUrl(QString::fromLatin1(seen.target)).query());
            const QString lat = query.queryItemValue(u"lat"_s);
            if (lat == u"0.00")
                return TinyHttpServer::Answer{200, "{\"error\":\"Unable to geocode\"}", {}}; // the sea
            if (lat == u"50.00")
                return TinyHttpServer::Answer{500, {}, {}};
            const char *code = lat.startsWith(u"38.7") ? "pt" : "it";
            return TinyHttpServer::Answer{200, QByteArray("{\"address\":{\"country_code\":\"") + code + "\"}}", {}};
        };
        CountryLookup lookup;
        lookup.setEndpoint(server.url(u"/reverse"_s));
        lookup.setInterval(1); // asked for less than the service allows: the limit holds
        QSignalSpy finished(&lookup, &CountryLookup::finished);
        QSignalSpy running(&lookup, &CountryLookup::runningChanged);
        const domain::GeoCoordinate lisbon{38.7223, -9.1393}, alfama{38.7139, -9.1300}, rome{41.9028, 12.4964},
            sea{0, 0}, broken{50, 8};
        QVERIFY(CountryLookup::cached(lisbon).isEmpty());
        lookup.start({{1, lisbon}, {2, alfama}, {3, rome}, {4, sea}, {5, broken}});
        QVERIFY(lookup.running());
        lookup.start({{9, rome}}); // a run is going on: nothing
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 30'000);
        QVERIFY(!lookup.running());
        QCOMPARE(running.count(), 2);
        // Alfama is in Lisbon's cell of the cache: answered by the first request, not asked for.
        QCOMPARE(server.count("/reverse"), 4);
        QCOMPARE(CountryLookup::cached(lisbon), u"PT"_s);
        QCOMPARE(CountryLookup::cached(alfama), u"PT"_s);
        QCOMPARE(CountryLookup::cached(rome), u"IT"_s);
        QVERIFY(CountryLookup::cached(sea).isEmpty());
        QVERIFY(CountryLookup::cached(broken).isEmpty());
        for (qsizetype i = 0; i < server.requests.size(); ++i) {
            const auto &seen = server.requests[i];
            // Who is asking, and only the neighbourhood: two decimals, the country level.
            QVERIFY2(seen.headers.value("user-agent").contains("Nextcloud"),
                     seen.headers.value("user-agent").constData());
            QVERIFY(!seen.headers.contains("authorization"));
            const QUrlQuery query(QUrl(QString::fromLatin1(seen.target)).query());
            QCOMPARE(query.queryItemValue(u"format"_s), u"jsonv2"_s);
            QCOMPARE(query.queryItemValue(u"zoom"_s), u"3"_s);
            QCOMPARE(query.queryItemValue(u"lat"_s).section(u'.', 1).size(), 2);
            QCOMPARE(query.queryItemValue(u"lon"_s).section(u'.', 1).size(), 2);
            // Never more than one a second (a lower bound, with a little room for the two clocks).
            if (i > 0)
                QVERIFY2(seen.at - server.requests[i - 1].at >= CountryLookup::minimumIntervalMs - 50,
                         qPrintable(QString::number(seen.at - server.requests[i - 1].at)));
        }
        QCOMPARE(server.requests.first().target, QByteArray("/reverse?format=jsonv2&zoom=3&lat=38.72&lon=-9.14"));
        // Again: what was found is not asked for a second time; the two without an answer are, a second apart from
        // the last run's requests as well.
        const qint64 lastOfFirstRun = server.requests.last().at;
        server.requests.clear();
        lookup.start({{1, lisbon}, {3, rome}, {4, sea}});
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 2, 30'000);
        QCOMPARE(server.count("/reverse"), 1);
        QVERIFY(server.requests.first().at - lastOfFirstRun >= CountryLookup::minimumIntervalMs - 50);
    }

    void aRunHasALimitAndCanBeCancelled()
    {
        TinyHttpServer server;
        server.handler = [](const TinyHttpServer::Seen &) { return std::nullopt; }; // never answers
        CountryLookup lookup;
        lookup.setEndpoint(server.url(u"/reverse"_s));
        QList<CountryLookup::Place> places;
        for (int i = 0; i < 100; ++i)
            places.append(CountryLookup::Place{i, domain::GeoCoordinate{10.0 + i * 0.5, 20.0}});
        QSignalSpy finished(&lookup, &CountryLookup::finished);
        lookup.start(places);
        QTRY_COMPARE(server.count(), 1);
        QTest::qWait(300);
        QCOMPARE(server.count(), 1); // one at a time
        lookup.cancel();
        QVERIFY(!lookup.running());
        QCOMPARE(finished.count(), 0);
        QVERIFY(CountryLookup::maximumPerRun <= 40);
    }
};

QTEST_GUILESS_MAIN(TestMapServices)
#include "test_map_services.moc"
