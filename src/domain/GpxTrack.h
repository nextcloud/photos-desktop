// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// GPS track geotagging (SPEC-2026-11-27 §7.1 row §16.4, Apple §16.4.3): a recorded track from GPX (`trkpt`, `wpt`,
// `rtept` with
// `<time>`) or KML (`gx:Track` with `when`/`gx:coord`, placemarks with a `TimeStamp` and a `Point`), and the position
// of each photo at its capture time: interpolated between two points up to 15 minutes apart, else the nearest point
// within the tolerance. The camera clock offset is applied to the photos' times before matching. Pure.
// Ported from photos-apple: PhotosDomain/Organize/GeoTrack.swift.

#pragma once

#include "model/Model.h"

#include <QByteArray>
#include <QList>
#include <QString>

#include <optional>

namespace ncp::domain {

struct GpxTrack
{
    struct Point
    {
        /// Unix seconds (UTC).
        double time = 0;
        double latitude = 0;
        double longitude = 0;
        std::optional<double> altitude;
    };

    /// Sorted by time; points without a time are left out (they cannot be matched).
    QList<Point> points;
    QString name;

    bool isEmpty() const { return points.isEmpty(); }
    double start() const { return points.isEmpty() ? 0 : points.first().time; }
    double end() const { return points.isEmpty() ? 0 : points.last().time; }

    enum class Error { None, Unreadable, NoTimedPoints };
    /// Reads GPX or KML. `error` says why the result is empty.
    static GpxTrack parse(const QByteArray &data, Error *error = nullptr);
    /// Several files make one track.
    static GpxTrack merged(const QList<GpxTrack> &tracks);
    /// ISO 8601 as GPX and KML write it (fractions, `Z` or an offset; without a zone GPX means UTC). NaN when unreadable.
    static double parseTime(const QString &text);
    /// Sorts the points by time.
    void sort();
};

namespace GpxTagger {

/// A photo to place: its id and capture time (Unix seconds); `latitude`/`longitude` when it has a position already.
struct Photo
{
    FileId fileId = 0;
    double time = 0;
    std::optional<double> latitude;
    std::optional<double> longitude;
};

struct Match
{
    FileId fileId = 0;
    double latitude = 0;
    double longitude = 0;
    std::optional<double> altitude;
    /// Seconds between the photo and the nearest track point.
    double distance = 0;
    /// Between two points (interpolated) rather than taken from one.
    bool interpolated = false;
};

/// Two points further apart than this are not interpolated between (a gap in the recording).
inline constexpr double defaultInterpolationGap = 15 * 60;
inline constexpr double defaultTolerance = 5 * 60;

/// Positions for the photos. `offset` is added to each capture time (the camera clock's error or its zone);
/// `tolerance` is the longest time between a photo and the nearest point when it is not interpolated.
QList<Match> match(const QList<Photo> &photos, const GpxTrack &track, double offset = 0, double tolerance = defaultTolerance,
                   double interpolationGap = defaultInterpolationGap);

/// The camera clock offset that places the most photos: whole quarter hours from −14 h to +14 h, the one closest to
/// zero among equals. When at least three photos have positions already, the offset whose matches agree with them
/// (within 1 km) wins instead. Nothing when no offset places any photo.
std::optional<double> suggestedOffset(const QList<Photo> &photos, const GpxTrack &track, double tolerance = defaultTolerance);

/// Between two longitudes the short way round (across ±180°).
double interpolateLongitude(double a, double b, double fraction);
/// Great-circle distance in metres.
double distanceMeters(double lat1, double lon1, double lat2, double lon2);

} // namespace GpxTagger

} // namespace ncp::domain
