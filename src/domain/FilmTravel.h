// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Where photos were taken one after the other, as stops and the distance between them (Apple §15.1): a trip film's map
// flights and the "kilometres travelled" of the year in review.
// Ported from photos-apple: PhotosDomain/TravelRoute.swift.

#pragma once

#include "MapClusters.h"

#include <QString>
#include <QStringList>

#include <optional>
#include <vector>

namespace ncp::domain {

namespace TravelRoute {
/// Photos within this distance of a stop's first photo belong to the stop.
constexpr double stopRadiusKilometres = 25.0;
/// A lone far-away photo between two photos of one stop taken within this many hours is a detour, not a stop.
constexpr double detourHours = 6.0;
/// Mean Earth radius (IUGG).
constexpr double earthRadiusKilometres = 6371.0088;

/// One located photo.
struct Point
{
    GeoPoint location;
    /// Unix seconds.
    double date = 0;
    QString name;
};

/// One place the photos stayed at for a while.
struct Stop
{
    /// The mean position of the stop's photos.
    GeoPoint centre;
    /// The most frequent place name of its photos, if they have any.
    QString name;
    /// Indexes (into the points given to `stops`) of the photos taken there.
    std::vector<int> members;
    double start = 0;
    double end = 0;
};

/// Great-circle distance in kilometres (haversine).
double distance(const GeoPoint &a, const GeoPoint &b);
/// The stops of photos in the order they were taken: consecutive photos within `radius` of the stop's first photo form
/// one stop. A single photo far away within a few hours between two photos of the same stop is left out.
std::vector<Stop> stops(const std::vector<Point> &points, double radius = stopRadiusKilometres);
/// Kilometres between consecutive stops, as the crow flies.
double kilometres(const std::vector<Stop> &stops);
} // namespace TravelRoute

/// Where a set of photos was taken: distinct places and countries, and the kilometres between the stops.
struct TravelStats
{
    struct Sample
    {
        std::optional<GeoPoint> location;
        double date = 0;
        QString place;
        QString country;
    };

    /// Distinct place names, most photographed first.
    QStringList places;
    /// Distinct countries (from the server's place data), most photographed first.
    QStringList countries;
    double kilometres = 0;
    std::vector<TravelRoute::Stop> stops;

    TravelStats() = default;
    explicit TravelStats(const std::vector<Sample> &samples);

    /// Distinct non-empty names, most frequent first (ties by name).
    static QStringList ranked(const QStringList &names);
};

/// A usable coordinate as a point, or nothing (0/0, out of range, missing).
std::optional<GeoPoint> filmGeoPoint(std::optional<double> latitude, std::optional<double> longitude);

} // namespace ncp::domain
