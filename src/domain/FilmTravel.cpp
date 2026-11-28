// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosDomain/TravelRoute.swift.

#include "FilmTravel.h"

#include <QHash>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <numeric>

namespace ncp::domain {

std::optional<GeoPoint> filmGeoPoint(std::optional<double> latitude, std::optional<double> longitude)
{
    if (!latitude || !longitude || !isValidCoordinate(*latitude, *longitude))
        return std::nullopt;
    GeoPoint point;
    point.latitude = *latitude;
    point.longitude = *longitude;
    return point;
}

namespace TravelRoute {

double distance(const GeoPoint &a, const GeoPoint &b)
{
    constexpr double radians = std::numbers::pi / 180;
    const double lat1 = a.latitude * radians;
    const double lat2 = b.latitude * radians;
    const double dLat = lat2 - lat1;
    const double dLon = (b.longitude - a.longitude) * radians;
    const double h = std::sin(dLat / 2) * std::sin(dLat / 2) + std::cos(lat1) * std::cos(lat2) * std::sin(dLon / 2) * std::sin(dLon / 2);
    return 2 * earthRadiusKilometres * std::asin(std::min(1.0, std::sqrt(h)));
}

std::vector<Stop> stops(const std::vector<Point> &points, double radius)
{
    std::vector<int> order(points.size());
    std::iota(order.begin(), order.end(), 0);
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return points[size_t(a)].date < points[size_t(b)].date; });
    std::vector<std::vector<int>> groups;
    std::vector<GeoPoint> anchors;
    for (const int index : order) {
        const GeoPoint &location = points[size_t(index)].location;
        if (!anchors.empty() && distance(anchors.back(), location) <= radius) {
            groups.back().push_back(index);
        } else {
            groups.push_back({index});
            anchors.push_back(location);
        }
    }
    // A one-photo detour between two parts of the same stop: drop it and join the parts.
    std::vector<std::vector<int>> merged;
    std::vector<GeoPoint> mergedAnchors;
    size_t position = 0;
    while (position < groups.size()) {
        const auto &group = groups[position];
        if (group.size() == 1 && !mergedAnchors.empty() && position + 1 < groups.size()
            && distance(mergedAnchors.back(), anchors[position + 1]) <= radius && !merged.empty() && !merged.back().empty()) {
            const int before = merged.back().back();
            const int after = groups[position + 1].front();
            if (points[size_t(after)].date - points[size_t(before)].date <= detourHours * 3600) {
                merged.back().insert(merged.back().end(), groups[position + 1].begin(), groups[position + 1].end());
                position += 2;
                continue;
            }
        }
        merged.push_back(group);
        mergedAnchors.push_back(anchors[position]);
        position += 1;
    }
    std::vector<Stop> result;
    result.reserve(merged.size());
    for (const auto &members : merged) {
        Stop stop;
        double latitude = 0;
        double longitude = 0;
        QHash<QString, int> counts;
        stop.start = points[size_t(members.front())].date;
        stop.end = stop.start;
        for (const int member : members) {
            const Point &p = points[size_t(member)];
            latitude += p.location.latitude;
            longitude += p.location.longitude;
            if (!p.name.isEmpty())
                counts[p.name] += 1;
            stop.start = std::min(stop.start, p.date);
            stop.end = std::max(stop.end, p.date);
        }
        stop.centre.latitude = latitude / double(members.size());
        stop.centre.longitude = longitude / double(members.size());
        int best = 0;
        for (auto it = counts.cbegin(); it != counts.cend(); ++it) {
            if (it.value() > best || (it.value() == best && it.key() < stop.name)) {
                best = it.value();
                stop.name = it.key();
            }
        }
        stop.members = members;
        result.push_back(std::move(stop));
    }
    return result;
}

double kilometres(const std::vector<Stop> &stops)
{
    double total = 0;
    for (size_t i = 1; i < stops.size(); ++i)
        total += distance(stops[i - 1].centre, stops[i].centre);
    return total;
}

} // namespace TravelRoute

TravelStats::TravelStats(const std::vector<Sample> &samples)
{
    QStringList placeNames;
    QStringList countryNames;
    std::vector<TravelRoute::Point> points;
    for (const auto &sample : samples) {
        placeNames.append(sample.place);
        countryNames.append(sample.country);
        if (sample.location)
            points.push_back({*sample.location, sample.date, sample.place});
    }
    places = ranked(placeNames);
    countries = ranked(countryNames);
    stops = TravelRoute::stops(points);
    kilometres = TravelRoute::kilometres(stops);
}

QStringList TravelStats::ranked(const QStringList &names)
{
    QHash<QString, int> counts;
    for (const auto &name : names) {
        const QString trimmed = name.trimmed();
        if (!trimmed.isEmpty())
            counts[trimmed] += 1;
    }
    QStringList result = counts.keys();
    std::sort(result.begin(), result.end(), [&](const QString &a, const QString &b) {
        return counts[a] != counts[b] ? counts[a] > counts[b] : a < b;
    });
    return result;
}

} // namespace ncp::domain
