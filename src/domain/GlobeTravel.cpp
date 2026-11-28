// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosDomain/Travel.swift.

#include "GlobeTravel.h"

#include <QMap>
#include <QSet>

#include <algorithm>
#include <tuple>

namespace ncp::domain {

namespace {

std::vector<std::vector<LocatedItem>> visitGroups(const std::vector<LocatedItem> &sorted)
{
    std::vector<std::vector<LocatedItem>> groups;
    std::optional<GeoCoordinate> seed;
    for (const auto &item : sorted) {
        if (seed && !groups.empty() && item.timestamp - groups.back().back().timestamp <= GlobeTravel::visitGap &&
            seed->distance(item.coordinate) <= GlobeTravel::visitRadius) {
            groups.back().push_back(item);
        } else {
            groups.push_back({item});
            seed = item.coordinate;
        }
    }
    return groups;
}

/// Visits within `placeRadius` of a place's first (largest) visit belong to it. Returns the places' visits (oldest
/// first, places ordered by their first visit) and each visit's place.
std::pair<std::vector<QList<int>>, std::vector<int>> placesOf(const std::vector<std::vector<LocatedItem>> &groups)
{
    std::vector<int> bySize(groups.size());
    for (size_t i = 0; i < groups.size(); ++i)
        bySize[i] = int(i);
    std::sort(bySize.begin(), bySize.end(), [&](int a, int b) {
        return std::make_pair(groups[size_t(a)].size(), -a) > std::make_pair(groups[size_t(b)].size(), -b);
    });
    std::vector<GeoCoordinate> seeds;
    std::vector<QList<int>> members;
    GeoGrid grid(GlobeTravel::placeRadius);
    for (const int visit : bySize) {
        const auto coordinate = groups[size_t(visit)].front().coordinate;
        int nearest = -1;
        double nearestDistance = 0;
        for (const int index : grid.candidates(coordinate)) {
            const double distance = seeds[size_t(index)].distance(coordinate);
            if (distance > GlobeTravel::placeRadius)
                continue;
            if (nearest < 0 || std::tie(distance, index) < std::tie(nearestDistance, nearest)) {
                nearest = index;
                nearestDistance = distance;
            }
        }
        if (nearest >= 0) {
            members[size_t(nearest)].append(visit);
        } else {
            grid.insert(int(seeds.size()), coordinate);
            seeds.push_back(coordinate);
            members.push_back({visit});
        }
    }
    for (auto &list : members)
        std::sort(list.begin(), list.end());
    std::sort(members.begin(), members.end(), [](const QList<int> &a, const QList<int> &b) { return a.first() < b.first(); });
    std::vector<int> assignment(groups.size(), 0);
    for (size_t index = 0; index < members.size(); ++index) {
        for (const int visit : members[index])
            assignment[size_t(visit)] = int(index);
    }
    return {members, assignment};
}

/// A favourite, else the photo in the middle.
qint64 coverOf(const std::vector<LocatedItem> &group)
{
    for (const auto &item : group) {
        if (item.isFavorite)
            return item.fileId;
    }
    return group[group.size() / 2].fileId;
}

bool byItemCountThenId(int aCount, int aId, int bCount, int bId)
{
    return std::make_pair(aCount, -aId) > std::make_pair(bCount, -bId);
}

} // namespace

GlobeTravel::GlobeTravel(const CalendarContext &calendar)
    : m_calendar(calendar)
{
}

GlobeTravel::GlobeTravel(const std::vector<LocatedItem> &items, const CalendarContext &calendar)
    : m_calendar(calendar)
{
    std::vector<LocatedItem> sorted;
    for (const auto &item : items) {
        if (item.coordinate.isValid())
            sorted.push_back(item);
    }
    std::sort(sorted.begin(), sorted.end(), [](const LocatedItem &a, const LocatedItem &b) {
        return std::tie(a.timestamp, a.fileId) < std::tie(b.timestamp, b.fileId);
    });
    const auto groups = visitGroups(sorted);
    const auto [places, assignment] = placesOf(groups);
    for (size_t index = 0; index < groups.size(); ++index) {
        const auto &group = groups[index];
        GeoCentroid centroid;
        QStringList names, countries;
        Visit visit;
        for (const auto &item : group) {
            centroid.add(item.coordinate);
            names.append(item.place);
            countries.append(item.countryCode);
            visit.items.append(item.fileId);
        }
        visit.id = int(index);
        visit.coordinate = *centroid.value();
        visit.start = group.front().timestamp;
        visit.end = group.back().timestamp;
        visit.cover = coverOf(group);
        visit.placeName = mostFrequent(names);
        visit.countryCode = mostFrequent(countries);
        visit.place = assignment[index];
        m_visits.push_back(visit);
    }
    for (size_t index = 0; index < places.size(); ++index) {
        const auto &members = places[index];
        GeoCentroid centroid;
        QStringList names, countries;
        int count = 0;
        int largest = members.first();
        for (const int visit : members) {
            const auto &group = groups[size_t(visit)];
            centroid.add(group.front().coordinate, int(group.size()));
            for (const auto &item : group) {
                names.append(item.place);
                countries.append(item.countryCode);
            }
            count += int(group.size());
            if (std::make_pair(group.size(), -visit) > std::make_pair(groups[size_t(largest)].size(), -largest))
                largest = visit;
        }
        Place place;
        place.id = int(index);
        place.coordinate = *centroid.value();
        place.name = mostFrequent(names);
        place.countryCode = mostFrequent(countries);
        place.visits = members;
        place.itemCount = count;
        place.cover = coverOf(groups[size_t(largest)]);
        place.firstVisit = groups[size_t(members.first())].front().timestamp;
        place.lastVisit = groups[size_t(members.last())].back().timestamp;
        m_places.push_back(place);
    }

    // Home: the place with photos on the most different days (ties: the most photos, then the first).
    std::optional<std::tuple<int, int, int>> best;
    for (const auto &place : m_places) {
        QSet<QDate> days;
        for (const int index : place.visits) {
            const auto &visit = m_visits[size_t(index)];
            const QDateTime end = m_calendar.fromSeconds(visit.end);
            QDateTime day = m_calendar.fromSeconds(visit.start);
            // Each day of the visit counts (a stay of a week at home is seven days).
            while (day <= end) {
                days.insert(day.date());
                day = day.addDays(1);
            }
            days.insert(end.date());
        }
        const int dayCount = int(days.size());
        if (!best || std::make_pair(dayCount, place.itemCount) > std::make_pair(std::get<1>(*best), std::get<2>(*best)))
            best = std::make_tuple(place.id, dayCount, place.itemCount);
    }
    if (best)
        m_home = std::get<0>(*best);
    makeTrips();
}

int GlobeTravel::yearOf(double seconds) const
{
    return m_calendar.fromSeconds(seconds).date().year();
}

bool GlobeTravel::isAtHome(const Visit &visit) const
{
    if (!m_home)
        return false;
    return visit.place == *m_home || visit.coordinate.distance(m_places[size_t(*m_home)].coordinate) <= homeRadius;
}

void GlobeTravel::makeTrips()
{
    std::vector<QList<int>> runs;
    QList<int> current;
    for (const auto &visit : m_visits) {
        if (isAtHome(visit)) {
            if (!current.isEmpty())
                runs.push_back(current);
            current.clear();
            continue;
        }
        if (!current.isEmpty() && visit.start - m_visits[size_t(current.last())].end > tripGap) {
            runs.push_back(current);
            current.clear();
        }
        current.append(visit.id);
    }
    if (!current.isEmpty())
        runs.push_back(current);

    m_trips.clear();
    for (size_t index = 0; index < runs.size(); ++index) {
        const auto &run = runs[index];
        Trip trip;
        trip.id = int(index);
        if (m_home)
            trip.path.push_back(m_places[size_t(*m_home)].coordinate);
        if (m_home)
            trip.stops.append(*m_home);
        QHash<QString, int> counts;
        int largest = run.first();
        for (const int v : run) {
            const auto &visit = m_visits[size_t(v)];
            trip.path.push_back(visit.coordinate);
            trip.stops.append(visit.place);
            const QString &name = m_places[size_t(visit.place)].name;
            if (!name.isEmpty())
                counts[name] += int(visit.items.size());
            trip.itemCount += int(visit.items.size());
            if (std::make_pair(visit.items.size(), -v) > std::make_pair(m_visits[size_t(largest)].items.size(), -largest))
                largest = v;
        }
        if (m_home) {
            trip.path.push_back(m_places[size_t(*m_home)].coordinate);
            trip.stops.append(*m_home);
        }
        for (size_t i = 1; i < trip.path.size(); ++i)
            trip.distance += trip.path[i - 1].distance(trip.path[i]);
        QList<std::pair<QString, int>> named(counts.keyValueBegin(), counts.keyValueEnd());
        std::sort(named.begin(), named.end(), [](const auto &a, const auto &b) {
            return a.second != b.second ? a.second > b.second : a.first < b.first;
        });
        for (const auto &[name, count] : named)
            trip.placeNames.append(name);
        trip.start = m_visits[size_t(run.first())].start;
        trip.end = m_visits[size_t(run.last())].end;
        trip.visits = run;
        trip.cover = m_visits[size_t(largest)].cover;
        m_trips.push_back(trip);
    }
}

QList<int> GlobeTravel::years() const
{
    QSet<int> set;
    for (const auto &visit : m_visits)
        set.insert(yearOf(visit.start));
    QList<int> result(set.begin(), set.end());
    std::sort(result.begin(), result.end(), std::greater<int>());
    return result;
}

bool GlobeTravel::isIn(std::optional<int> year, double start, double end) const
{
    if (!year)
        return true;
    return yearOf(start) <= *year && yearOf(end) >= *year;
}

std::vector<GlobeTravel::Trip> GlobeTravel::trips(std::optional<int> year) const
{
    std::vector<Trip> result;
    for (const auto &trip : m_trips) {
        if (isIn(year, trip.start, trip.end))
            result.push_back(trip);
    }
    return result;
}

std::vector<GlobeTravel::Visit> GlobeTravel::visits(std::optional<int> year) const
{
    std::vector<Visit> result;
    for (const auto &visit : m_visits) {
        if (isIn(year, visit.start, visit.end))
            result.push_back(visit);
    }
    return result;
}

std::vector<GlobeTravel::Place> GlobeTravel::places(std::optional<int> year) const
{
    QSet<int> ids;
    for (const auto &visit : visits(year))
        ids.insert(visit.place);
    std::vector<Place> result;
    for (const auto &place : m_places) {
        if (ids.contains(place.id))
            result.push_back(place);
    }
    std::sort(result.begin(), result.end(),
              [](const Place &a, const Place &b) { return byItemCountThenId(a.itemCount, a.id, b.itemCount, b.id); });
    return result;
}

std::vector<GlobeTravel::Leg> GlobeTravel::legs(std::optional<int> year) const
{
    QHash<QString, Leg> legs;
    for (const auto &trip : trips(year)) {
        QSet<QString> seen;
        for (int i = 1; i < trip.stops.size(); ++i) {
            const int a = trip.stops[i - 1];
            const int b = trip.stops[i];
            if (a == b)
                continue;
            Leg leg{std::min(a, b), std::max(a, b), 1, trip.start};
            const QString id = leg.id();
            if (seen.contains(id))
                continue;
            seen.insert(id);
            auto found = legs.find(id);
            if (found != legs.end()) {
                found->count += 1;
                found->latest = std::max(found->latest, trip.start);
            } else {
                legs.insert(id, leg);
            }
        }
    }
    std::vector<Leg> result(legs.cbegin(), legs.cend());
    std::sort(result.begin(), result.end(), [](const Leg &a, const Leg &b) {
        return a.latest != b.latest ? a.latest < b.latest : a.id() < b.id();
    });
    return result;
}

QString GlobeTravel::countryCode(const Visit &visit) const
{
    return visit.countryCode.isEmpty() ? m_places[size_t(visit.place)].countryCode : visit.countryCode;
}

std::vector<GlobeTravel::Country> GlobeTravel::countries(std::optional<int> year) const
{
    QHash<QString, Country> result;
    QStringList order;
    for (const auto &visit : visits(year)) {
        const QString code = countryCode(visit);
        if (code.isEmpty())
            continue;
        const int visitYear = yearOf(visit.start);
        auto found = result.find(code);
        if (found != result.end()) {
            found->lastVisit = std::max(found->lastVisit, visit.end);
            if (!found->years.contains(visitYear))
                found->years.append(visitYear);
            found->itemCount += int(visit.items.size());
            if (!found->places.contains(visit.place))
                found->places.append(visit.place);
        } else {
            order.append(code);
            Country country;
            country.code = code;
            country.firstVisit = visit.start;
            country.lastVisit = visit.end;
            country.years = {visitYear};
            country.itemCount = int(visit.items.size());
            country.places = {visit.place};
            country.cover = m_places[size_t(visit.place)].cover;
            result.insert(code, country);
        }
    }
    std::vector<Country> list;
    for (const auto &code : order) {
        Country country = result.value(code);
        std::sort(country.years.begin(), country.years.end());
        // The cover of the place with the most photos in the country.
        int best = -1;
        for (const int place : country.places) {
            if (best < 0 || byItemCountThenId(m_places[size_t(place)].itemCount, place, m_places[size_t(best)].itemCount, best))
                best = place;
        }
        if (best >= 0)
            country.cover = m_places[size_t(best)].cover;
        list.push_back(country);
    }
    return list;
}

std::vector<GlobeTravel::Place> GlobeTravel::placesWithoutCountry() const
{
    std::vector<Place> result;
    for (const auto &place : m_places) {
        if (!place.countryCode.isEmpty())
            continue;
        const bool missing = std::any_of(place.visits.cbegin(), place.visits.cend(),
                                         [&](int visit) { return m_visits[size_t(visit)].countryCode.isEmpty(); });
        if (missing)
            result.push_back(place);
    }
    std::sort(result.begin(), result.end(),
              [](const Place &a, const Place &b) { return byItemCountThenId(a.itemCount, a.id, b.itemCount, b.id); });
    return result;
}

GlobeTravel GlobeTravel::assigningCountries(const QHash<int, QString> &codes) const
{
    GlobeTravel copy = *this;
    for (auto it = codes.cbegin(); it != codes.cend(); ++it) {
        const int place = it.key();
        if (place >= 0 && size_t(place) < copy.m_places.size() && copy.m_places[size_t(place)].countryCode.isEmpty())
            copy.m_places[size_t(place)].countryCode = it.value().toUpper();
    }
    return copy;
}

GlobeTravel::Stats GlobeTravel::stats(std::optional<int> year) const
{
    const auto visitList = visits(year);
    const auto tripList = trips(year);
    QSet<int> placeIds;
    Stats stats;
    for (const auto &visit : visitList) {
        placeIds.insert(visit.place);
        stats.items += int(visit.items.size());
    }
    if (m_home) {
        // Ascending ids, so ties keep the first place as Swift's set iteration would not guarantee anyway.
        QList<int> sortedIds(placeIds.begin(), placeIds.end());
        std::sort(sortedIds.begin(), sortedIds.end());
        for (const int place : sortedIds) {
            const double distance = m_places[size_t(place)].coordinate.distance(m_places[size_t(*m_home)].coordinate);
            if (!stats.farthest || distance > stats.farthest->second)
                stats.farthest = std::make_pair(place, distance);
        }
        if (stats.farthest && stats.farthest->second <= 0)
            stats.farthest.reset();
    }
    stats.countries = int(countries(year).size());
    stats.places = int(placeIds.size());
    stats.trips = int(tripList.size());
    for (const auto &trip : tripList)
        stats.distance += trip.distance;
    return stats;
}

QList<qint64> GlobeTravel::itemsOfPlace(int place, std::optional<int> year) const
{
    QList<qint64> result;
    if (place < 0 || size_t(place) >= m_places.size())
        return result;
    for (const int index : m_places[size_t(place)].visits) {
        const auto &visit = m_visits[size_t(index)];
        if (isIn(year, visit.start, visit.end))
            result += visit.items;
    }
    return result;
}

QList<qint64> GlobeTravel::itemsOfTrip(const Trip &trip) const
{
    QList<qint64> result;
    for (const int index : trip.visits)
        result += m_visits[size_t(index)].items;
    return result;
}

QList<qint64> GlobeTravel::itemsInCountry(const QString &code, std::optional<int> year) const
{
    QList<qint64> result;
    for (const auto &visit : visits(year)) {
        if (countryCode(visit) == code)
            result += visit.items;
    }
    return result;
}

QString GlobeTravel::flag(const QString &code)
{
    const QString upper = code.toUpper();
    if (upper.size() != 2)
        return {};
    char32_t scalars[2];
    for (int i = 0; i < 2; ++i) {
        const char16_t letter = upper[i].unicode();
        if (letter < u'A' || letter > u'Z')
            return {};
        scalars[i] = char32_t(127'397 + letter);
    }
    return QString::fromUcs4(scalars, 2);
}

double GlobeTravel::worldShare(int countries)
{
    return std::min(1.0, double(countries) / worldCountries);
}

} // namespace ncp::domain
