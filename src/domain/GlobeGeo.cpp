// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosDomain/Geo.swift.

#include "GlobeGeo.h"

#include <QSet>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace ncp::domain {

namespace {
constexpr double degrees = std::numbers::pi / 180.0;
}

bool GeoCoordinate::isValid() const
{
    return std::isfinite(latitude) && std::isfinite(longitude) && std::abs(latitude) <= 90 && std::abs(longitude) <= 180 &&
           !(latitude == 0 && longitude == 0);
}

double GeoCoordinate::distance(const GeoCoordinate &other) const
{
    const double phi1 = latitude * degrees;
    const double phi2 = other.latitude * degrees;
    const double dPhi = phi2 - phi1;
    const double dLambda = (other.longitude - longitude) * degrees;
    const double a = std::sin(dPhi / 2) * std::sin(dPhi / 2) +
                     std::cos(phi1) * std::cos(phi2) * std::sin(dLambda / 2) * std::sin(dLambda / 2);
    return 2 * earthRadius * std::atan2(std::sqrt(a), std::sqrt(std::max(0.0, 1 - a)));
}

std::optional<GeoCoordinate> GeoCoordinate::center(const std::vector<GeoCoordinate> &coordinates)
{
    GeoCentroid centroid;
    for (const auto &coordinate : coordinates)
        centroid.add(coordinate);
    return centroid.value();
}

void GeoCentroid::add(const GeoCoordinate &coordinate, int weight)
{
    double longitude = coordinate.longitude;
    if (m_reference) {
        if (longitude - *m_reference > 180)
            longitude -= 360;
        else if (*m_reference - longitude > 180)
            longitude += 360;
    } else {
        m_reference = longitude;
    }
    m_latitude += coordinate.latitude * weight;
    m_longitude += longitude * weight;
    m_count += weight;
}

std::optional<GeoCoordinate> GeoCentroid::value() const
{
    if (m_count <= 0)
        return std::nullopt;
    double longitude = m_longitude / m_count;
    if (longitude > 180)
        longitude -= 360;
    else if (longitude < -180)
        longitude += 360;
    return GeoCoordinate{m_latitude / m_count, longitude};
}

GeoGrid::GeoGrid(double radius)
    // One degree of latitude is 111.2 km everywhere.
    : m_cellDegrees(std::max(radius / 111'195.0, 1e-6))
{
}

int GeoGrid::row(double latitude) const
{
    return int(std::floor((latitude + 90) / m_cellDegrees));
}

int GeoGrid::columns(int row) const
{
    // As many as fit when each is at least `radius` wide at the row's edge nearest the pole. They divide the circle
    // evenly, so the cells on both sides of the antimeridian are as wide as the others.
    const double edge = std::min(90.0, std::max(std::abs(row * m_cellDegrees - 90), std::abs((row + 1) * m_cellDegrees - 90)));
    const double scale = std::cos(edge * degrees);
    if (scale < 1e-3)
        return 1;
    return std::max(1, int(std::floor(360 / (m_cellDegrees / scale))));
}

int GeoGrid::column(double longitude, int row) const
{
    const int count = columns(row);
    const int raw = int(std::floor((longitude + 180) / columnDegrees(row)));
    return (raw % count + count) % count;
}

void GeoGrid::insert(int value, const GeoCoordinate &coordinate)
{
    const int r = row(coordinate.latitude);
    m_cells[key(r, column(coordinate.longitude, r))].append(value);
}

QList<int> GeoGrid::candidates(const GeoCoordinate &coordinate) const
{
    const int center = row(coordinate.latitude);
    QList<int> result;
    for (int r = center - 1; r <= center + 1; ++r) {
        const int count = columns(r);
        const int c = column(coordinate.longitude, r);
        QSet<int> seen;
        for (int offset = -1; offset <= 1; ++offset) {
            const int wrapped = ((c + offset) % count + count) % count;
            if (seen.contains(wrapped))
                continue;
            seen.insert(wrapped);
            const auto found = m_cells.constFind(key(r, wrapped));
            if (found != m_cells.constEnd())
                result += *found;
        }
    }
    return result;
}

LocatedItem LocatedItem::make(qint64 fileId, double timestamp, double latitude, double longitude, const QString &place,
                              const QString &countryCode, bool isFavorite)
{
    LocatedItem item;
    item.fileId = fileId;
    item.timestamp = timestamp;
    item.coordinate = {latitude, longitude};
    item.place = place;
    item.countryCode = countryCode.toUpper();
    item.isFavorite = isFavorite;
    return item;
}

QString mostFrequent(const QStringList &names)
{
    QHash<QString, int> counts;
    for (const auto &name : names) {
        if (!name.isEmpty())
            ++counts[name];
    }
    QString best;
    int bestCount = 0;
    for (auto it = counts.cbegin(); it != counts.cend(); ++it) {
        if (it.value() > bestCount || (it.value() == bestCount && it.key() < best)) {
            best = it.key();
            bestCount = it.value();
        }
    }
    return best;
}

} // namespace ncp::domain
