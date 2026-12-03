// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Grid clustering of geotagged photos for the map (SPEC §7.8, Apple MP-1): the points are bucketed into square cells of
// the Web Mercator plane whose size follows the zoom level, one marker per non-empty cell. Linear in the number of
// points (50 000 in a few milliseconds; budget 200 ms, SPEC §10). No I/O, no GUI.
// Ported in spirit from photos-apple: PhotosStore/Queries/LibraryStore+Map.swift (cells of the visible span),
// PhotosDomain/Geo.swift (valid coordinates).

#pragma once

#include <QtGlobal>

#include <vector>

namespace ncp::domain {

/// A geotagged photo: where and when, and which.
struct GeoPoint
{
    double latitude = 0;
    double longitude = 0;
    /// Capture time (Unix seconds): the newest photo of a cluster is its cover.
    double timestamp = 0;
    qint64 fileId = 0;
    /// Covers are chosen among photos with a server preview first.
    bool hasPreview = true;
};

/// A usable coordinate: finite, in range, and not 0/0 (what broken GPS tags say).
bool isValidCoordinate(double latitude, double longitude);

/// A latitude/longitude rectangle. When `minLongitude > maxLongitude` it crosses the antimeridian.
struct GeoRegion
{
    double minLatitude = -90;
    double minLongitude = -180;
    double maxLatitude = 90;
    double maxLongitude = 180;

    bool contains(double latitude, double longitude) const;
    bool crossesAntimeridian() const { return minLongitude > maxLongitude; }
    bool operator==(const GeoRegion &) const = default;
};

struct MapCluster
{
    /// Where the marker goes: the mean position of the members (in the Mercator plane), kept inside the cell.
    double latitude = 0;
    double longitude = 0;
    int count = 0;
    /// Index into the clusterer's points of the newest member (with a preview, when one has).
    int cover = -1;
    /// The cell (row × cells per side + column): the same at one zoom level while the map moves.
    qint64 cell = 0;
    /// The smallest rectangle around the members. It lies inside the members' cell, so the photos in it are exactly the
    /// cluster's (what opening a cluster shows).
    GeoRegion bounds;
};

class MapClusterer
{
public:
    MapClusterer() = default;
    /// Drops points without a usable coordinate.
    explicit MapClusterer(std::vector<GeoPoint> points);

    const std::vector<GeoPoint> &points() const { return m_points; }
    int size() const { return int(m_points.size()); }
    /// The rectangle around all points (nothing sensible when empty).
    GeoRegion bounds() const { return m_bounds; }

    /// Markers for the points in `visible` (plus one cell around it, so markers at the edges do not pop) at a zoom level
    /// of 256-pixel tiles. Cells are `cellPixels` wide at the integral zoom level below, so they stay put while zooming
    /// between two levels. A marker sits at the mean position of its members, but at least `markerPixels / 2` inside
    /// its cell, so markers of neighbouring cells never overlap. Sorted by count, largest first.
    std::vector<MapCluster> clusters(double zoom, const GeoRegion &visible, double cellPixels = 96,
                                     double markerPixels = 0) const;

    /// Web Mercator in [0, 1): x grows east, y grows south.
    static double mercatorX(double longitude);
    static double mercatorY(double latitude);
    static double longitudeFromMercator(double x);
    static double latitudeFromMercator(double y);

private:
    std::vector<GeoPoint> m_points;
    std::vector<double> m_x;
    std::vector<double> m_y;
    GeoRegion m_bounds;
};

} // namespace ncp::domain
