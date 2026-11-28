// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "MapClusters.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <unordered_map>

namespace ncp::domain {

/// The Web Mercator projection ends here (a square world).
static constexpr double maxMercatorLatitude = 85.0511287798066;

bool isValidCoordinate(double latitude, double longitude)
{
    return std::isfinite(latitude) && std::isfinite(longitude) && std::abs(latitude) <= 90 && std::abs(longitude) <= 180 &&
           !(latitude == 0 && longitude == 0);
}

bool GeoRegion::contains(double latitude, double longitude) const
{
    if (latitude < minLatitude || latitude > maxLatitude)
        return false;
    if (crossesAntimeridian())
        return longitude >= minLongitude || longitude <= maxLongitude;
    return longitude >= minLongitude && longitude <= maxLongitude;
}

double MapClusterer::mercatorX(double longitude)
{
    return std::clamp((longitude + 180.0) / 360.0, 0.0, std::nextafter(1.0, 0.0));
}

double MapClusterer::mercatorY(double latitude)
{
    const double clamped = std::clamp(latitude, -maxMercatorLatitude, maxMercatorLatitude);
    const double radians = clamped * std::numbers::pi / 180.0;
    const double y = 0.5 - std::log(std::tan(std::numbers::pi / 4 + radians / 2)) / (2 * std::numbers::pi);
    return std::clamp(y, 0.0, std::nextafter(1.0, 0.0));
}

double MapClusterer::longitudeFromMercator(double x)
{
    return x * 360.0 - 180.0;
}

double MapClusterer::latitudeFromMercator(double y)
{
    const double n = std::numbers::pi * (1 - 2 * y);
    return std::atan(std::sinh(n)) * 180.0 / std::numbers::pi;
}

MapClusterer::MapClusterer(std::vector<GeoPoint> points)
{
    m_points.reserve(points.size());
    for (auto &point : points) {
        if (isValidCoordinate(point.latitude, point.longitude))
            m_points.push_back(point);
    }
    m_x.reserve(m_points.size());
    m_y.reserve(m_points.size());
    if (!m_points.empty())
        m_bounds = {90, 180, -90, -180};
    for (const auto &point : m_points) {
        m_x.push_back(mercatorX(point.longitude));
        m_y.push_back(mercatorY(point.latitude));
        m_bounds.minLatitude = std::min(m_bounds.minLatitude, point.latitude);
        m_bounds.maxLatitude = std::max(m_bounds.maxLatitude, point.latitude);
        m_bounds.minLongitude = std::min(m_bounds.minLongitude, point.longitude);
        m_bounds.maxLongitude = std::max(m_bounds.maxLongitude, point.longitude);
    }
}

std::vector<MapCluster> MapClusterer::clusters(double zoom, const GeoRegion &visible, double cellPixels,
                                               double markerPixels) const
{
    std::vector<MapCluster> result;
    if (m_points.empty() || !(cellPixels > 0))
        return result;
    // Cells per side of the world at the integral zoom level below (at most 2^31, enough for zoom 24).
    const double level = std::clamp(std::floor(std::isfinite(zoom) ? zoom : 0), 0.0, 24.0);
    const double perSide = std::max(1.0, std::floor(256.0 * std::exp2(level) / cellPixels));
    const qint64 cells = qint64(perSide);
    const double cell = 1.0 / perSide;
    // Half a marker in the plane (pixels only grow between this level and the next).
    const double inset = std::min(cell / 2, std::max(0.0, markerPixels) / 2 / (256.0 * std::exp2(level)));

    // The visible rectangle in the Mercator plane, one cell larger on each side.
    const double top = mercatorY(visible.maxLatitude) - cell;
    const double bottom = mercatorY(visible.minLatitude) + cell;
    double left = mercatorX(visible.minLongitude) - cell;
    double right = mercatorX(visible.maxLongitude) + cell;
    if (visible.crossesAntimeridian())
        right += 1.0;
    const bool allLongitudes = right - left >= 1.0;
    auto inside = [&](double x, double y) {
        if (y < top || y > bottom)
            return false;
        if (allLongitudes)
            return true;
        // The point, or its copy one world to the east or west, within [left, right].
        return (x >= left && x <= right) || (x + 1.0 >= left && x + 1.0 <= right) || (x - 1.0 >= left && x - 1.0 <= right);
    };

    struct Accumulator
    {
        double sumX = 0;
        double sumY = 0;
        int count = 0;
        int cover = -1;
        qint64 cell = 0;
        GeoRegion bounds{90, 180, -90, -180};
    };
    std::vector<Accumulator> accumulators;
    std::unordered_map<qint64, int> byCell;
    byCell.reserve(1024);
    for (int i = 0; i < int(m_points.size()); ++i) {
        const double x = m_x[size_t(i)];
        const double y = m_y[size_t(i)];
        if (!inside(x, y))
            continue;
        const qint64 column = std::min(cells - 1, qint64(x * perSide));
        const qint64 row = std::min(cells - 1, qint64(y * perSide));
        const qint64 key = row * cells + column;
        const auto [it, added] = byCell.try_emplace(key, int(accumulators.size()));
        if (added) {
            accumulators.emplace_back();
            accumulators.back().cell = key;
        }
        auto &a = accumulators[size_t(it->second)];
        const auto &point = m_points[size_t(i)];
        a.sumX += x;
        a.sumY += y;
        ++a.count;
        if (a.cover < 0) {
            a.cover = i;
        } else {
            const auto &current = m_points[size_t(a.cover)];
            if (point.hasPreview != current.hasPreview ? point.hasPreview : point.timestamp > current.timestamp)
                a.cover = i;
        }
        a.bounds.minLatitude = std::min(a.bounds.minLatitude, point.latitude);
        a.bounds.maxLatitude = std::max(a.bounds.maxLatitude, point.latitude);
        a.bounds.minLongitude = std::min(a.bounds.minLongitude, point.longitude);
        a.bounds.maxLongitude = std::max(a.bounds.maxLongitude, point.longitude);
    }

    result.reserve(accumulators.size());
    for (const auto &a : accumulators) {
        MapCluster cluster;
        cluster.count = a.count;
        cluster.cover = a.cover;
        cluster.cell = a.cell;
        cluster.bounds = a.bounds;
        const double column = double(a.cell % cells);
        const double row = double(a.cell / cells);
        const double x = std::clamp(a.sumX / a.count, column * cell + inset, (column + 1) * cell - inset);
        const double y = std::clamp(a.sumY / a.count, row * cell + inset, (row + 1) * cell - inset);
        cluster.longitude = longitudeFromMercator(x);
        cluster.latitude = latitudeFromMercator(y);
        result.push_back(cluster);
    }
    std::sort(result.begin(), result.end(), [this](const MapCluster &a, const MapCluster &b) {
        if (a.count != b.count)
            return a.count > b.count;
        return m_points[size_t(a.cover)].fileId > m_points[size_t(b.cover)].fileId;
    });
    return result;
}

} // namespace ncp::domain
