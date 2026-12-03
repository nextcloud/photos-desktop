// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Coordinates on the earth for the travel globe and "Then and now" (Apple §15.6): great-circle distances, the middle of
// some coordinates across the antimeridian, a spatial grid for "everything within r metres", and the few columns of a
// geotagged photo these features need.
// Ported from photos-apple: PhotosDomain/Geo.swift.

#pragma once

#include <QHash>
#include <QList>
#include <QString>

#include <optional>
#include <vector>

namespace ncp::domain {

/// A point on the earth in degrees (WGS 84, as in EXIF and on the server).
struct GeoCoordinate
{
    double latitude = 0;
    double longitude = 0;

    /// Mean earth radius in metres (IUGG).
    static constexpr double earthRadius = 6'371'008.8;

    /// A usable coordinate: in range, finite, and not 0/0 (what broken GPS tags say).
    bool isValid() const;
    /// Great-circle distance in metres (haversine).
    double distance(const GeoCoordinate &other) const;
    /// The middle of some coordinates (their mean, also across the antimeridian); nothing for none.
    static std::optional<GeoCoordinate> center(const std::vector<GeoCoordinate> &coordinates);

    bool operator==(const GeoCoordinate &) const = default;
};

/// The mean of some coordinates, also across the antimeridian (longitudes are unwrapped around the first one).
class GeoCentroid
{
public:
    void add(const GeoCoordinate &coordinate, int weight = 1);
    std::optional<GeoCoordinate> value() const;
    int count() const { return m_count; }

private:
    double m_latitude = 0;
    double m_longitude = 0;
    std::optional<double> m_reference;
    int m_count = 0;
};

/// Buckets coordinates into cells at least `radius` metres wide, so that everything within `radius` of a point is in
/// its cell or the eight around it. Cells of a row of latitude get wider in degrees towards the poles.
class GeoGrid
{
public:
    explicit GeoGrid(double radius);

    int row(double latitude) const;
    int columns(int row) const;
    double columnDegrees(int row) const { return 360.0 / columns(row); }
    int column(double longitude, int row) const;
    void insert(int value, const GeoCoordinate &coordinate);
    /// The values in the cells around a coordinate (a superset of those within `radius`), also across the antimeridian.
    QList<int> candidates(const GeoCoordinate &coordinate) const;

private:
    static qint64 key(int row, int column) { return (qint64(row) << 32) | quint32(column); }
    double m_cellDegrees;
    QHash<qint64, QList<int>> m_cells;
};

/// What travel and "Then and now" need to know about a geotagged photo: a few columns of the index.
struct LocatedItem
{
    qint64 fileId = 0;
    /// Unix seconds.
    double timestamp = 0;
    GeoCoordinate coordinate;
    /// The server's place name (`nc:metadata-photos-place`), e.g. "Lisbon"; empty for none.
    QString place;
    /// ISO 3166 country code from the server (`nc:metadata-photos-place-country`), upper case; empty for none.
    QString countryCode;
    bool isFavorite = false;

    static LocatedItem make(qint64 fileId, double timestamp, double latitude, double longitude, const QString &place = {},
                            const QString &countryCode = {}, bool isFavorite = false);
    bool operator==(const LocatedItem &) const = default;
};

/// The most frequent of some names (ties: alphabetically first), empty when there are none.
QString mostFrequent(const QStringList &names);

} // namespace ncp::domain
