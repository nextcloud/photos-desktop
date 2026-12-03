// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosDomain/PhotoOfTheDay.swift.

#include "PhotoOfDay.h"

#include "Memories.h"

#include <QDateTime>
#include <QHash>

#include <algorithm>
#include <array>
#include <cmath>

using namespace Qt::StringLiterals;

namespace ncp::domain::PhotoOfDay {

bool isScreenshotLike(const PhotoOfDayCandidate &candidate)
{
    const QString mime = candidate.mimeType.toLower();
    if (mime == u"image/png" || mime == u"image/gif")
        return true;
    const QString name = candidate.name.toLower();
    static const std::array<QString, 6> words{u"screenshot"_s, u"screen shot"_s, u"bildschirmfoto"_s, u"capture d"_s,
                                              u"captura de pantalla"_s, u"schermafbeelding"_s};
    for (const auto &word : words) {
        if (name.contains(word))
            return true;
    }
    return false;
}

double quality(const PhotoOfDayCandidate &candidate)
{
    if (isScreenshotLike(candidate))
        return -1;
    const double pixels = double(candidate.width) * double(candidate.height);
    const bool known = candidate.width > 0 && candidate.height > 0;
    if (known && pixels < 500'000)
        return -1;
    double score = 1;
    if (candidate.isFavorite)
        score += 3;
    if (candidate.hasPeople)
        score += 1.5;
    if (pixels >= 2'000'000)
        score += 1;
    if (!candidate.place.isEmpty())
        score += 0.25;
    if (known) {
        const double aspect = double(candidate.width) / double(candidate.height);
        if (aspect < 0.45 || aspect > 2.2)
            score -= 1; // panoramas and slivers look poor on a card or a desktop
    }
    return score;
}

qint64 dayNumber(double unixSeconds)
{
    // 2001-01-01T00:00:00Z, the reference date of the Apple app's day numbers.
    constexpr double reference = 978'307'200;
    return qint64(std::floor((unixSeconds - reference) / 86'400));
}

quint64 mix(qint64 seed, qint64 fileId)
{
    // Wrapping arithmetic as in Swift's `&*` / `&+` (two's complement, done unsigned to avoid signed overflow).
    quint64 z = quint64(seed) * 0x9E3779B9ULL + quint64(fileId);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

namespace {

const PhotoOfDayCandidate *best(const std::vector<const PhotoOfDayCandidate *> &pool, double day, const QSet<qint64> &excluding)
{
    const qint64 seed = dayNumber(day);
    const PhotoOfDayCandidate *result = nullptr;
    double resultQuality = 0;
    for (const auto *candidate : pool) {
        if (excluding.contains(candidate->fileId))
            continue;
        const double q = quality(*candidate);
        if (q < 0)
            continue;
        if (!result || q > resultQuality || (q == resultQuality && mix(seed, candidate->fileId) > mix(seed, result->fileId))) {
            result = candidate;
            resultQuality = q;
        }
    }
    return result;
}

} // namespace

std::optional<PhotoOfDayChoice> choose(double day, const std::vector<PhotoOfDayCandidate> &onThisDay,
                                       const std::vector<PhotoOfDayCandidate> &favorites, const QSet<qint64> &recentlyShown,
                                       const QTimeZone &zone)
{
    const QDateTime now = QDateTime::fromSecsSinceEpoch(qint64(day), zone);
    const QDate today = now.date();
    CalendarContext calendar;
    calendar.zone = zone;
    // Years ago as On this day counts them: by the window around this date in an earlier year that holds the photo, so
    // a photo of 30 December is "1 year ago" on 1 January, and one of last week is none.
    const auto windows = Memories::onThisDayWindows(now, calendar);
    std::vector<const PhotoOfDayCandidate *> sameDay;
    std::vector<const PhotoOfDayCandidate *> nearby;
    QHash<qint64, int> yearsAgo;
    for (const auto &candidate : onThisDay) {
        const auto window = std::find_if(windows.begin(), windows.end(),
                                         [&](const Memories::Window &w) { return w.contains(candidate.timestamp); });
        if (window == windows.end())
            continue;
        yearsAgo.insert(candidate.fileId, window->yearsAgo);
        nearby.push_back(&candidate);
        const QDate date = QDateTime::fromSecsSinceEpoch(qint64(candidate.timestamp), zone).date();
        if (date.month() == today.month() && date.day() == today.day())
            sameDay.push_back(&candidate);
    }
    // The same calendar day first; the days next to it only when that day has nothing good.
    for (const auto &[pool, exact] : {std::pair{&sameDay, true}, std::pair{&nearby, false}}) {
        if (const auto *found = best(*pool, day, recentlyShown)) {
            return PhotoOfDayChoice{
                found->fileId, exact ? PhotoOfDayChoice::Reason::YearsAgo : PhotoOfDayChoice::Reason::AroundThisDay,
                yearsAgo.value(found->fileId), found->timestamp, found->place};
        }
    }
    std::vector<const PhotoOfDayCandidate *> favoritePool;
    for (const auto &candidate : favorites) {
        if (candidate.isFavorite)
            favoritePool.push_back(&candidate);
    }
    const auto *found = best(favoritePool, day, recentlyShown);
    if (!found)
        found = best(favoritePool, day, {}); // a repeat is better than nothing
    if (found)
        return PhotoOfDayChoice{found->fileId, PhotoOfDayChoice::Reason::Favorite, 0, found->timestamp, found->place};
    return std::nullopt;
}

} // namespace ncp::domain::PhotoOfDay
