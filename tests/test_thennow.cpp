// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Geo helpers, "Then and now", the time-lapse plan and the travel history (Apple §15.6). Cases ported from
// photos-apple: PhotosDomainTests/PlacesDelightTests.swift.

#include "domain/GlobeTravel.h"
#include "domain/ThenNow.h"

#include <QSet>
#include <QTest>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <random>

using namespace ncp::domain;
using namespace Qt::StringLiterals;

namespace {

CalendarContext utc()
{
    return CalendarContext{QTimeZone::UTC, QLocale(QLocale::English, QLocale::UnitedStates)};
}

double date(int year, int month = 6, int day = 1, int hour = 12)
{
    return double(QDateTime(QDate(year, month, day), QTime(hour, 0), QTimeZone::UTC).toSecsSinceEpoch());
}

LocatedItem item(qint64 id, double latitude, double longitude, double time, const QString &place = {},
                 const QString &country = {}, bool favorite = false)
{
    return LocatedItem::make(id, time, latitude, longitude, place, country, favorite);
}

/// Metres north of a coordinate, in degrees of latitude.
double north(double metres)
{
    return metres / 111'195;
}

std::vector<LocatedItem> shuffled(std::vector<LocatedItem> items)
{
    std::mt19937 generator(42);
    std::shuffle(items.begin(), items.end(), generator);
    return items;
}

/// Home in Berlin with photos on many days, a trip to Lisbon and Porto in 2019, Rome in 2023, a day trip to Potsdam.
std::vector<LocatedItem> library()
{
    std::vector<LocatedItem> items;
    qint64 id = 1;
    auto add = [&](double latitude, double longitude, double time, const QString &place, const QString &country) {
        items.push_back(item(id++, latitude, longitude, time, place, country));
    };
    for (int day = 1; day <= 28; day += 3)
        add(52.52, 13.405, date(2019, 3, day), u"Berlin"_s, u"DE"_s);
    add(38.7223, -9.1393, date(2019, 5, 1), u"Lisbon"_s, u"PT"_s);
    add(38.7223, -9.1393, date(2019, 5, 2), u"Lisbon"_s, u"PT"_s);
    add(41.1579, -8.6291, date(2019, 5, 4), u"Porto"_s, u"PT"_s);
    for (int day = 1; day <= 28; day += 4)
        add(52.52, 13.405, date(2019, 9, day), u"Berlin"_s, u"DE"_s);
    add(52.39, 13.065, date(2020, 7, 1), u"Potsdam"_s, u"DE"_s); // 27 km: still home
    add(41.9028, 12.4964, date(2023, 4, 1), u"Rome"_s, {});      // no country on the server
    add(41.9028, 12.4964, date(2023, 4, 2), u"Rome"_s, {});
    for (int day = 1; day <= 5; ++day)
        add(52.52, 13.405, date(2023, 10, day * 5), u"Berlin"_s, u"DE"_s);
    return items;
}

ThenNowSpot makeSpot(const QString &id, const QString &name, const QList<ThenNowSpot::Year> &years)
{
    ThenNowSpot spot;
    spot.id = id;
    spot.center = {1, 1};
    spot.placeName = name;
    spot.years = years;
    return spot;
}

} // namespace

class TestThenNow : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void distancesAreGreatCircles()
    {
        const GeoCoordinate lisbon{38.7223, -9.1393};
        const GeoCoordinate berlin{52.52, 13.405};
        QVERIFY(std::abs(lisbon.distance(berlin) - 2'312'000) < 10'000);
        QCOMPARE(lisbon.distance(lisbon), 0.0);
        // Across the antimeridian: two points 0.2° apart, not 359.8°.
        QVERIFY(std::abs(GeoCoordinate{0, 179.9}.distance(GeoCoordinate{0, -179.9}) - 22'239) < 50);
        QVERIFY(!(GeoCoordinate{0, 0}).isValid());
        QVERIFY(!(GeoCoordinate{91, 0}).isValid());
        QVERIFY((GeoCoordinate{-33.9, 151.2}).isValid());
    }

    void centroidWrapsAroundTheAntimeridian()
    {
        GeoCentroid centroid;
        centroid.add({10, 179});
        centroid.add({20, -179});
        const auto value = centroid.value();
        QVERIFY(value);
        QVERIFY(std::abs(value->latitude - 15) < 1e-9);
        QVERIFY(std::abs(std::abs(value->longitude) - 180) < 1e-9);
    }

    void gridFindsEverythingWithinItsRadius()
    {
        for (const double latitude : {0.0, 45.0, 70.0, 85.0, 89.95, -60.0}) {
            for (const double longitude : {0.0, 179.9995, -179.9995}) {
                const GeoCoordinate center{latitude, longitude};
                GeoGrid grid(100);
                QSet<int> expected;
                for (int index = 0; index < 36; ++index) {
                    const double angle = index * 10 * std::numbers::pi / 180;
                    const double metres = 99.0;
                    const double latitudeOffset = metres * std::cos(angle) / 111'195;
                    const double longitudeOffset =
                        metres * std::sin(angle) / (111'195 * std::max(std::cos(latitude * std::numbers::pi / 180), 1e-6));
                    double pointLongitude = longitude + longitudeOffset;
                    if (pointLongitude > 180)
                        pointLongitude -= 360;
                    else if (pointLongitude < -180)
                        pointLongitude += 360;
                    const GeoCoordinate point{std::min(90.0, latitude + latitudeOffset), pointLongitude};
                    if (point.distance(center) > 100)
                        continue;
                    grid.insert(index, point);
                    expected.insert(index);
                }
                const auto found = grid.candidates(center);
                const QSet<int> foundSet(found.begin(), found.end());
                QVERIFY2(foundSet.contains(expected), qPrintable(u"at %1, %2"_s.arg(latitude).arg(longitude)));
            }
        }
    }

    void spotsNeedTwoYearsWithin100Metres()
    {
        const std::vector<LocatedItem> items{
            item(1, 38.7139, -9.1334, date(2014), u"Lisbon"_s, u"PT"_s),
            item(2, 38.7139 + north(30), -9.1334, date(2019), u"Lisbon"_s, u"PT"_s),
            item(3, 38.7139 - north(40), -9.1334, date(2025), u"Lisbon"_s, u"PT"_s, true),
            item(4, 38.7139 + north(10), -9.1334, date(2025, 7), u"Lisbon"_s, u"PT"_s),
            item(5, 38.7139 + north(300), -9.1334, date(2016), u"Lisbon"_s),
            item(6, 52.52, 13.405, date(2020)),
            item(7, 52.52, 13.405, date(2020, 8)),
            item(8, 41.8902, 12.4922, date(2011), u"Rome"_s),
            item(9, 41.8902, 12.4923, date(2022), u"Rome"_s),
        };
        const auto spots = ThenNow::spots(shuffled(items), utc());
        QCOMPARE(spots.size(), size_t(2));
        const auto &lisbon = spots[0];
        QCOMPARE(lisbon.placeName, u"Lisbon"_s);
        QCOMPARE(lisbon.countryCode, u"PT"_s);
        QCOMPARE(lisbon.years.size(), 3);
        QCOMPARE(lisbon.years[0].year, 2014);
        QCOMPARE(lisbon.years[2].year, 2025);
        QCOMPARE(lisbon.years[2].items, (QList<qint64>{3, 4})); // the favourite leads its year
        QCOMPARE(lisbon.covers(), (QList<qint64>{1, 2, 3}));
        QCOMPARE(ThenNow::title(lisbon, u"?"_s), u"Lisbon · 2014 · 2019 · 2025"_s);
        QCOMPARE(spots[1].placeName, u"Rome"_s);
        QCOMPARE(spots[1].years[0].year, 2011);
        QCOMPARE(spots[1].years[1].year, 2022);
    }

    void titlesShortenLongYearLists()
    {
        QList<ThenNowSpot::Year> years;
        for (int year = 2010; year <= 2016; ++year)
            years.append(ThenNowSpot::Year{year, {qint64(year)}});
        const auto spot = makeSpot(u"s"_s, {}, years);
        QCOMPARE(ThenNow::title(spot, u"Here"_s), u"Here · 2010 · 2011 · 2012 · … · 2016"_s);
    }

    void viewerSpotIsCentredOnThePhoto()
    {
        const auto photo = item(10, 48.8584, 2.2945, date(2024), u"Paris"_s);
        const std::vector<LocatedItem> nearby{
            item(11, 48.8584 + north(80), 2.2945, date(2012), u"Paris"_s),
            item(12, 48.8584 + north(150), 2.2945, date(2015), u"Paris"_s), // too far from this photo
            item(13, 48.8584 - north(20), 2.2945, date(2024, 9), u"Paris"_s, {}, true),
        };
        auto all = nearby;
        all.push_back(photo);
        const auto spot = ThenNow::spotAround(photo, all, utc());
        QVERIFY(spot);
        QCOMPARE(spot->years.size(), 2);
        QCOMPARE(spot->years[0].year, 2012);
        QCOMPARE(spot->years[1].items, (QList<qint64>{10, 13})); // the photo itself leads, before the favourite
        QVERIFY(!ThenNow::spotAround(photo, {nearby[1]}, utc()));
    }

    void distinctPlacesKeepOneSpotPerName()
    {
        const QList<ThenNowSpot::Year> years{{2000, {1}}, {2001, {2}}};
        const auto result = ThenNow::distinctPlaces({makeSpot(u"a"_s, u"Lisbon"_s, years), makeSpot(u"b"_s, u"Lisbon"_s, years),
                                                     makeSpot(u"c"_s, {}, years), makeSpot(u"d"_s, {}, years),
                                                     makeSpot(u"e"_s, u"Rome"_s, years)},
                                                    3);
        QCOMPARE(result.size(), size_t(3));
        QCOMPARE(result[0].id, u"a"_s);
        QCOMPARE(result[1].id, u"c"_s);
        QCOMPARE(result[2].id, u"d"_s);
    }

    void comparedPhotosAreSpreadOverTheYear()
    {
        ThenNowSpot::Year year{2020, {}};
        for (int i = 1; i <= 100; ++i)
            year.items.append(i);
        const auto compared = ThenNow::compared(year, 6);
        QCOMPARE(compared.size(), 6);
        QCOMPARE(compared.mid(0, 3), (QList<qint64>{1, 2, 3}));
        QCOMPARE(QSet<qint64>(compared.begin(), compared.end()).size(), 6);
        QVERIFY(compared.last() > 60);
        QCOMPARE(ThenNow::compared(ThenNowSpot::Year{2020, {5, 6}}, 6), (QList<qint64>{5, 6}));
    }

    void alignedYearsLeadWithTheMatchingView()
    {
        const auto spot = makeSpot(u"s"_s, u"X"_s, {{2015, {11, 12, 13}}, {2020, {21, 22, 23, 29}}, {2025, {31, 33}}});
        auto view = [](qint64 id) { return double(id % 10); };
        auto byView = [&](qint64 a, qint64 b) -> std::optional<double> { return std::abs(view(a) - view(b)); };
        QCOMPARE(ThenNow::alignedYears(spot, std::nullopt, 4, byView).covers(), (QList<qint64>{11, 21, 31}));
        QCOMPARE(ThenNow::alignedYears(spot, 2020, 1, byView).covers(), (QList<qint64>{11, 21, 31}));
        const auto shifted = ThenNow::alignedYears(spot, std::nullopt, 4, [](qint64 a, qint64 b) -> std::optional<double> {
            const QSet<qint64> match{33, 13, 23};
            return match.contains(a) && match.contains(b) ? 0.0 : 5.0;
        });
        QCOMPARE(shifted.covers(), (QList<qint64>{13, 23, 33}));
        QCOMPARE(shifted.years[2].items, (QList<qint64>{33, 31}));
        QVERIFY(ThenNow::alignedYears(spot, std::nullopt, 4, [](qint64, qint64) -> std::optional<double> { return std::nullopt; }) ==
                spot);
    }

    void timeLapseHoldsFadesAndStops()
    {
        const auto plan = TimeLapsePlan::make(3, 2, 1, 1.1);
        QCOMPARE(plan.duration(), 8.0);
        const auto start = plan.moment(0);
        QVERIFY(start.from == 0 && start.to == 1 && start.mix == 0);
        const auto fading = plan.moment(2.5);
        QVERIFY(fading.from == 0 && fading.to == 1 && std::abs(fading.mix - 0.5) < 1e-9);
        QCOMPARE(plan.moment(2.4).captioned(), 0);
        QCOMPARE(plan.moment(2.6).captioned(), 1);
        const auto second = plan.moment(3.5);
        QVERIFY(second.from == 1 && second.mix == 0);
        const auto end = plan.moment(100);
        QVERIFY(end.from == 2 && end.mix == 0);
        QVERIFY(std::abs(plan.moment(2.999).toScale - plan.moment(3.0).fromScale) < 0.01);
        QVERIFY(plan.moment(1).fromScale > 1 && plan.moment(1).fromScale <= 1.1);
        QCOMPARE(plan.frameTimes(10).size(), size_t(80));
    }

    void playerLoopsAndRespectsReducedMotion()
    {
        const auto plan = TimeLapsePlan::player(2, true);
        QCOMPARE(plan.zoom, 1.0);
        QVERIFY(plan.loops);
        const auto wrap = plan.moment(plan.segment() + plan.hold + plan.fade / 2);
        QVERIFY(wrap.from == 1 && wrap.to == 0 && wrap.mix > 0.4);
        QCOMPARE(plan.moment(plan.duration() + 0.1).from, 0);
        QCOMPARE(TimeLapsePlan::make(0).moment(3).mix, 0.0);
    }

    void historyFindsHomeTripsAndPlaces()
    {
        const auto items = library();
        const GlobeTravel history(shuffled(items), utc());
        QVERIFY(history.home());
        QCOMPARE(history.places()[size_t(*history.home())].name, u"Berlin"_s);
        QSet<QString> names;
        for (const auto &place : history.places())
            names.insert(place.name);
        QCOMPARE(names, (QSet<QString>{u"Berlin"_s, u"Lisbon"_s, u"Porto"_s, u"Potsdam"_s, u"Rome"_s}));
        QCOMPARE(history.trips().size(), size_t(2));
        const auto &portugal = history.trips()[0];
        QCOMPARE(portugal.placeNames, (QStringList{u"Lisbon"_s, u"Porto"_s}));
        QCOMPARE(portugal.path.size(), size_t(4));
        const std::vector<GeoCoordinate> expected{{52.52, 13.405}, {38.7223, -9.1393}, {41.1579, -8.6291}, {52.52, 13.405}};
        double length = 0;
        for (size_t i = 1; i < expected.size(); ++i)
            length += expected[i - 1].distance(expected[i]);
        QVERIFY(std::abs(portugal.distance - length) < 100);
        QCOMPARE(history.trips()[1].placeNames, QStringList{u"Rome"_s});
        QCOMPARE(history.years(), (QList<int>{2023, 2020, 2019}));
    }

    void statsAndCountriesPerYear()
    {
        const auto items = library();
        GlobeTravel history(items, utc());
        const auto all = history.stats();
        QCOMPARE(all.countries, 2); // Rome has no country yet
        QCOMPARE(all.trips, 2);
        QCOMPARE(all.places, 5);
        QCOMPARE(all.items, int(items.size()));
        QVERIFY(all.farthest);
        QCOMPARE(history.places()[size_t(all.farthest->first)].name, u"Lisbon"_s);

        const auto missing = history.placesWithoutCountry();
        QVERIFY(!missing.empty());
        QCOMPARE(missing.front().name, u"Rome"_s);
        history = history.assigningCountries({{missing.front().id, u"it"_s}});
        QVERIFY(history.placesWithoutCountry().empty());
        const auto countries = history.countries();
        QStringList codes;
        for (const auto &country : countries)
            codes.append(country.code);
        QCOMPARE(codes, (QStringList{u"DE"_s, u"PT"_s, u"IT"_s}));
        QCOMPARE(countries[0].years, (QList<int>{2019, 2020, 2023}));
        QCOMPARE(countries[1].places.size(), 2);
        QCOMPARE(history.itemsInCountry(u"IT"_s).size(), 2);

        const auto year2019 = history.stats(2019);
        QCOMPARE(year2019.countries, 2);
        QCOMPARE(year2019.trips, 1);
        QCOMPARE(year2019.distance, history.trips()[0].distance);
        QCOMPARE(history.stats(2023).countries, 2);
        QCOMPARE(history.countries(2020).size(), size_t(1));
        QCOMPARE(history.countries(2020)[0].code, u"DE"_s);
        QCOMPARE(history.places(2023).front().name, u"Berlin"_s);
        QCOMPARE(history.stats(2021).items, 0);
    }

    void legsAreDrawnOncePerPairOfPlaces()
    {
        std::vector<LocatedItem> items;
        for (const auto &entry : library()) {
            if (entry.place == u"Berlin")
                items.push_back(entry);
        }
        items.push_back(item(900, 38.7223, -9.1393, date(2024, 2, 1), u"Lisbon"_s));
        items.push_back(item(901, 52.52, 13.405, date(2024, 3, 1), u"Berlin"_s));
        items.push_back(item(902, 38.7223, -9.1393, date(2025, 2, 1), u"Lisbon"_s));
        items.push_back(item(903, 41.1579, -8.6291, date(2025, 2, 3), u"Porto"_s));
        items.push_back(item(904, 52.52, 13.405, date(2025, 3, 1), u"Berlin"_s));
        items.push_back(item(905, 38.7223, -9.1393, date(2026, 2, 1), u"Lisbon"_s));
        const GlobeTravel history(items, utc());
        QCOMPARE(history.trips().size(), size_t(3));
        const auto legs = history.legs();
        QCOMPARE(legs.size(), size_t(3));
        auto name = [&](int place) { return history.places()[size_t(place)].name; };
        const auto homeLisbon = std::find_if(legs.begin(), legs.end(), [&](const GlobeTravel::Leg &leg) {
            return QSet<QString>{name(leg.from), name(leg.to)} == QSet<QString>{u"Berlin"_s, u"Lisbon"_s};
        });
        QVERIFY(homeLisbon != legs.end());
        QCOMPARE(homeLisbon->count, 3);
        QCOMPARE(homeLisbon->latest, date(2026, 2, 1));
        QCOMPARE(legs.back().id(), homeLisbon->id());
        QCOMPARE(history.legs(2025).size(), size_t(3));
        QCOMPARE(history.legs(2024).size(), size_t(1));
        QCOMPARE(history.legs(2024)[0].count, 1);
        QStringList stops;
        for (const int stop : history.trips()[1].stops)
            stops.append(name(stop));
        QCOMPARE(stops, (QStringList{u"Berlin"_s, u"Lisbon"_s, u"Porto"_s, u"Berlin"_s}));
    }

    void itemsOfPlacesAndTrips()
    {
        const GlobeTravel history(library(), utc());
        const auto lisbon = std::find_if(history.places().begin(), history.places().end(),
                                         [](const GlobeTravel::Place &place) { return place.name == u"Lisbon"; });
        QVERIFY(lisbon != history.places().end());
        QCOMPARE(history.itemsOfPlace(lisbon->id).size(), 2);
        QCOMPARE(history.itemsOfTrip(history.trips()[0]).size(), 3);
        QVERIFY(history.itemsOfPlace(999).isEmpty());
    }

    void tripsSplitOnLongGapsAndWithoutHome()
    {
        const std::vector<LocatedItem> items{
            item(1, 35.68, 139.69, date(2018, 1, 1)), item(2, 35.68, 139.69, date(2018, 1, 2)),
            item(3, 35.68, 139.69, date(2018, 1, 3)), item(4, -33.86, 151.2, date(2019, 2, 1)),
            item(5, -36.85, 174.76, date(2019, 2, 3)), item(6, -33.86, 151.2, date(2019, 6, 1)),
        };
        const GlobeTravel history(items, utc());
        QVERIFY(history.home());
        QCOMPARE(history.places()[size_t(*history.home())].coordinate.latitude, 35.68);
        QCOMPARE(history.trips().size(), size_t(2));
        QCOMPARE(history.trips()[0].visits.size(), 2);
        QCOMPARE(GlobeTravel(std::vector<LocatedItem>{}, utc()).stats().distance, 0.0);
        QVERIFY(!GlobeTravel(std::vector<LocatedItem>{}, utc()).home());
    }

    void flagsAndWorldShare()
    {
        QCOMPARE(GlobeTravel::flag(u"pt"_s), u"🇵🇹"_s);
        QVERIFY(GlobeTravel::flag(u"PRT"_s).isEmpty());
        QVERIFY(GlobeTravel::flag(u"1A"_s).isEmpty());
        QCOMPARE(GlobeTravel::worldShare(39), 0.2);
        QCOMPARE(GlobeTravel::worldShare(400), 1.0);
    }
};

QTEST_GUILESS_MAIN(TestThenNow)
#include "test_thennow.moc"
