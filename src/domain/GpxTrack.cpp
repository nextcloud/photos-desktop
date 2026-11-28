// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "GpxTrack.h"

#include <QDateTime>
#include <QRegularExpression>
#include <QStringList>
#include <QTimeZone>
#include <QXmlStreamReader>

#include <algorithm>
#include <cmath>
#include <limits>

using namespace Qt::StringLiterals;

namespace ncp::domain {

namespace {

bool validPosition(double latitude, double longitude)
{
    return std::isfinite(latitude) && std::isfinite(longitude) && std::abs(latitude) <= 90 && std::abs(longitude) <= 180 &&
           !(latitude == 0 && longitude == 0);
}

struct Coordinate
{
    double latitude = 0;
    double longitude = 0;
    std::optional<double> altitude;
};

/// KML writes "lon lat [alt]" (gx:coord) or "lon,lat[,alt]" (coordinates).
std::optional<Coordinate> kmlCoordinate(const QString &text)
{
    static const QRegularExpression separators(u"[\\s,]+"_s);
    const QStringList parts = text.trimmed().split(separators, Qt::SkipEmptyParts);
    if (parts.size() < 2)
        return std::nullopt;
    bool okLon = false, okLat = false;
    const double longitude = parts[0].toDouble(&okLon);
    const double latitude = parts[1].toDouble(&okLat);
    if (!okLon || !okLat)
        return std::nullopt;
    Coordinate c{latitude, longitude, std::nullopt};
    if (parts.size() > 2) {
        bool ok = false;
        const double altitude = parts[2].toDouble(&ok);
        if (ok)
            c.altitude = altitude;
    }
    return c;
}

} // namespace

double GpxTrack::parseTime(const QString &text)
{
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty())
        return std::numeric_limits<double>::quiet_NaN();
    QDateTime date = QDateTime::fromString(trimmed, Qt::ISODateWithMs);
    if (!date.isValid())
        date = QDateTime::fromString(trimmed, Qt::ISODate);
    if (!date.isValid())
        return std::numeric_limits<double>::quiet_NaN();
    // Without a zone: GPX requires UTC.
    static const QRegularExpression zone(u"(Z|[+-]\\d{2}:?\\d{2})$"_s);
    if (!zone.match(trimmed).hasMatch())
        date.setTimeZone(QTimeZone::UTC);
    return double(date.toMSecsSinceEpoch()) / 1000.0;
}

void GpxTrack::sort()
{
    std::stable_sort(points.begin(), points.end(), [](const Point &a, const Point &b) { return a.time < b.time; });
}

GpxTrack GpxTrack::merged(const QList<GpxTrack> &tracks)
{
    GpxTrack result;
    for (const auto &track : tracks) {
        result.points += track.points;
        if (result.name.isEmpty())
            result.name = track.name;
    }
    result.sort();
    return result;
}

GpxTrack GpxTrack::parse(const QByteArray &data, Error *error)
{
    GpxTrack track;
    QXmlStreamReader xml(data);
    QStringList path;
    // GPX point being read.
    std::optional<double> latitude, longitude, elevation;
    double time = std::numeric_limits<double>::quiet_NaN();
    // KML gx:Track: `when` and `gx:coord` come as two lists of the same length.
    QList<double> whens;
    QList<std::optional<Coordinate>> coords;
    // KML placemark.
    double placemarkTime = std::numeric_limits<double>::quiet_NaN();
    std::optional<Coordinate> placemarkCoordinate;
    bool sawRoot = false;

    auto finishTrack = [&] {
        for (qsizetype i = 0; i < std::min(whens.size(), coords.size()); ++i) {
            const auto &c = coords[i];
            if (!std::isfinite(whens[i]) || !c || !validPosition(c->latitude, c->longitude))
                continue;
            track.points.append({whens[i], c->latitude, c->longitude, c->altitude});
        }
        whens.clear();
        coords.clear();
    };

    while (!xml.atEnd()) {
        const auto token = xml.readNext();
        if (token == QXmlStreamReader::StartElement) {
            const QString element = xml.name().toString();
            if (!sawRoot) {
                sawRoot = true;
                if (element != u"gpx" && element != u"kml") {
                    if (error)
                        *error = Error::Unreadable;
                    return {};
                }
            }
            const QString parent = path.isEmpty() ? QString() : path.last();
            path.append(element);
            if (element == u"trkpt" || element == u"wpt" || element == u"rtept") {
                bool ok = false;
                const double lat = xml.attributes().value(u"lat").toDouble(&ok);
                latitude = ok ? std::optional<double>(lat) : std::nullopt;
                const double lon = xml.attributes().value(u"lon").toDouble(&ok);
                longitude = ok ? std::optional<double>(lon) : std::nullopt;
                elevation.reset();
                time = std::numeric_limits<double>::quiet_NaN();
            } else if (element == u"Placemark") {
                placemarkTime = std::numeric_limits<double>::quiet_NaN();
                placemarkCoordinate.reset();
            } else if (element == u"Track") {
                whens.clear();
                coords.clear();
            } else if (element == u"ele") {
                bool ok = false;
                const double value = xml.readElementText().toDouble(&ok);
                if (ok)
                    elevation = value;
                path.removeLast();
            } else if (element == u"time") {
                time = parseTime(xml.readElementText());
                path.removeLast();
            } else if (element == u"name") {
                const QString value = xml.readElementText().trimmed();
                if (track.name.isEmpty() && !value.isEmpty() &&
                    (parent == u"trk" || parent == u"metadata" || parent == u"Document"))
                    track.name = value;
                path.removeLast();
            } else if (element == u"when") {
                const double value = parseTime(xml.readElementText());
                if (parent == u"Track")
                    whens.append(value);
                else
                    placemarkTime = value; // TimeStamp/when of a placemark
                path.removeLast();
            } else if (element == u"coord") {
                coords.append(kmlCoordinate(xml.readElementText()));
                path.removeLast();
            } else if (element == u"coordinates") {
                const QString text = xml.readElementText();
                if (path.contains(u"Point"_s))
                    placemarkCoordinate = kmlCoordinate(text);
                path.removeLast();
            }
        } else if (token == QXmlStreamReader::EndElement) {
            const QString element = xml.name().toString();
            if (element == u"trkpt" || element == u"wpt" || element == u"rtept") {
                if (latitude && longitude && std::isfinite(time) && validPosition(*latitude, *longitude))
                    track.points.append({time, *latitude, *longitude, elevation});
            } else if (element == u"Track") {
                finishTrack();
            } else if (element == u"Placemark") {
                if (std::isfinite(placemarkTime) && placemarkCoordinate &&
                    validPosition(placemarkCoordinate->latitude, placemarkCoordinate->longitude))
                    track.points.append(
                        {placemarkTime, placemarkCoordinate->latitude, placemarkCoordinate->longitude, placemarkCoordinate->altitude});
            }
            if (!path.isEmpty())
                path.removeLast();
        }
    }
    finishTrack();
    if (xml.hasError() && track.points.isEmpty()) {
        if (error)
            *error = Error::Unreadable;
        return {};
    }
    if (track.points.isEmpty()) {
        if (error)
            *error = sawRoot ? Error::NoTimedPoints : Error::Unreadable;
        return {};
    }
    track.sort();
    if (error)
        *error = Error::None;
    return track;
}

namespace GpxTagger {

double interpolateLongitude(double a, double b, double fraction)
{
    double delta = b - a;
    if (delta > 180)
        delta -= 360;
    if (delta < -180)
        delta += 360;
    double value = a + delta * fraction;
    if (value > 180)
        value -= 360;
    if (value < -180)
        value += 360;
    return value;
}

double distanceMeters(double lat1, double lon1, double lat2, double lon2)
{
    constexpr double radius = 6'371'000;
    constexpr double toRadians = 3.14159265358979323846 / 180.0;
    const double dLat = (lat2 - lat1) * toRadians;
    const double dLon = (lon2 - lon1) * toRadians;
    const double a = std::sin(dLat / 2) * std::sin(dLat / 2) +
                     std::cos(lat1 * toRadians) * std::cos(lat2 * toRadians) * std::sin(dLon / 2) * std::sin(dLon / 2);
    return 2 * radius * std::atan2(std::sqrt(a), std::sqrt(1 - a));
}

QList<Match> match(const QList<Photo> &photos, const GpxTrack &track, double offset, double tolerance, double interpolationGap)
{
    QList<Match> result;
    const auto &points = track.points;
    if (points.isEmpty())
        return result;
    for (const auto &photo : photos) {
        const double t = photo.time + offset;
        // First point with time >= t.
        const auto it = std::lower_bound(points.begin(), points.end(), t, [](const GpxTrack::Point &p, double v) { return p.time < v; });
        const qsizetype after = it - points.begin();
        const bool hasAfter = after < points.size();
        const bool hasBefore = after > 0;
        if (hasBefore && hasAfter) {
            const auto &p0 = points[after - 1];
            const auto &p1 = points[after];
            if (p1.time - p0.time <= interpolationGap && p1.time > p0.time) {
                // Close points: the recording was continuous here, so the position between them is good enough.
                const double fraction = (t - p0.time) / (p1.time - p0.time);
                Match m;
                m.fileId = photo.fileId;
                m.latitude = p0.latitude + (p1.latitude - p0.latitude) * fraction;
                m.longitude = interpolateLongitude(p0.longitude, p1.longitude, fraction);
                if (p0.altitude && p1.altitude)
                    m.altitude = *p0.altitude + (*p1.altitude - *p0.altitude) * fraction;
                else
                    m.altitude = p0.altitude ? p0.altitude : p1.altitude;
                m.distance = std::min(t - p0.time, p1.time - t);
                m.interpolated = true;
                result.append(m);
                continue;
            }
        }
        // The nearest single point.
        std::optional<qsizetype> nearest;
        if (hasBefore)
            nearest = after - 1;
        if (hasAfter && (!nearest || std::abs(points[after].time - t) < std::abs(points[*nearest].time - t)))
            nearest = after;
        if (!nearest)
            continue;
        const auto &point = points[*nearest];
        const double distance = std::abs(point.time - t);
        if (distance > tolerance)
            continue;
        result.append({photo.fileId, point.latitude, point.longitude, point.altitude, distance, false});
    }
    return result;
}

std::optional<double> suggestedOffset(const QList<Photo> &photos, const GpxTrack &track, double tolerance)
{
    if (photos.isEmpty() || track.isEmpty())
        return std::nullopt;
    QList<Photo> located;
    QHash<FileId, Photo> byId;
    for (const auto &photo : photos) {
        if (photo.latitude && photo.longitude) {
            located.append(photo);
            byId.insert(photo.fileId, photo);
        }
    }
    std::optional<std::pair<double, int>> best;
    for (int step = -56; step <= 56; ++step) {
        const double offset = step * 900.0;
        int score = 0;
        if (located.size() >= 3) {
            // Agreement of known positions: matches closer than 1 km count.
            for (const auto &m : match(located, track, offset, tolerance)) {
                const auto &photo = byId[m.fileId];
                if (distanceMeters(*photo.latitude, *photo.longitude, m.latitude, m.longitude) < 1000)
                    ++score;
            }
        } else {
            score = int(match(photos, track, offset, tolerance).size());
        }
        if (score <= 0)
            continue;
        if (!best || score > best->second || (score == best->second && std::abs(offset) < std::abs(best->first)))
            best = {offset, score};
    }
    if (!best)
        return std::nullopt;
    return best->first;
}

} // namespace GpxTagger

} // namespace ncp::domain
