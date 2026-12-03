// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Photo of the day (SPEC-2026-11-27 §7.1 row §15.8.4, §8.8; Apple §15.8.4): a good photo taken on this calendar day in
// an earlier year, else within ±3 days, else a favourite not shown in the last 60 days. Deterministic for a day. Ported
// from photos-apple: PhotosDomain/PhotoOfTheDay.swift.

#pragma once

#include <QSet>
#include <QString>
#include <QTimeZone>

#include <optional>
#include <vector>

namespace ncp::domain {

/// A photo that could be the photo of the day, as the index knows it.
struct PhotoOfDayCandidate
{
    qint64 fileId = 0;
    /// Unix seconds.
    double timestamp = 0;
    bool isFavorite = false;
    int width = 4032;
    int height = 3024;
    QString name = QStringLiteral("IMG.jpg");
    QString mimeType = QStringLiteral("image/jpeg");
    QString place;
    /// Somebody is recognised in it (a person of the Recognize app).
    bool hasPeople = false;
};

/// The photo chosen for a day and why.
struct PhotoOfDayChoice
{
    enum class Reason {
        /// Taken on this day so many years ago.
        YearsAgo,
        /// Taken a few days before or after this day, so many years ago.
        AroundThisDay,
        /// A favourite (no photo of this day was good enough).
        Favorite
    };
    qint64 fileId = 0;
    Reason reason = Reason::Favorite;
    /// Years ago for `YearsAgo` and `AroundThisDay`.
    int years = 0;
    double takenAt = 0;
    QString place;
    bool operator==(const PhotoOfDayChoice &) const = default;
};

namespace PhotoOfDay {
/// A photo shown in this many days is not shown again (unless nothing else is left).
inline constexpr int repeatWindowDays = 60;
/// Photos within this many days of the date (in earlier years) are candidates.
inline constexpr int nearbyDays = 3;

/// How good a photo is as a photo of the day; screenshots and tiny images score below zero and are never chosen.
double quality(const PhotoOfDayCandidate &candidate);
/// Screenshots and graphics: PNG/GIF files and names like "Screenshot…".
bool isScreenshotLike(const PhotoOfDayCandidate &candidate);

/// Chooses the photo for the day `day` is in (in `zone`).
/// `onThisDay`: photos taken within a few days of this day's date in earlier years (more is fine, they are filtered);
/// `favorites`: favourites to fall back on; `recentlyShown`: photos shown in the last `repeatWindowDays` days.
std::optional<PhotoOfDayChoice> choose(double day, const std::vector<PhotoOfDayCandidate> &onThisDay,
                                       const std::vector<PhotoOfDayCandidate> &favorites, const QSet<qint64> &recentlyShown,
                                       const QTimeZone &zone = QTimeZone::systemTimeZone());

/// Days since 2001-01-01 in UTC: the same number all day long wherever the device is.
qint64 dayNumber(double unixSeconds);
/// A stable mix of the day and the file id (SplitMix64).
quint64 mix(qint64 seed, qint64 fileId);
} // namespace PhotoOfDay

} // namespace ncp::domain
