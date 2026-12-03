// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// "Then and now" (Apple §15.6, Apple TN-1…TN-4): spots the user took photos at in several years, the photo each year
// shows best, and the timing of the time-lapse that plays them.
// Ported from photos-apple: PhotosDomain/ThenAndNow.swift, TimeLapsePlan.swift.

#pragma once

#include "DateText.h"
#include "GlobeGeo.h"

#include <QList>
#include <QString>

#include <functional>
#include <optional>
#include <vector>

namespace ncp::domain {

/// A spot the user took photos at in several years: "Lisbon · 2014 · 2019 · 2025".
struct ThenNowSpot
{
    /// The photos of one year at the spot, the one that shows it best first (never empty).
    struct Year
    {
        int year = 0;
        QList<qint64> items;
        qint64 cover() const { return items.value(0); }
        bool operator==(const Year &) const = default;
    };

    QString id;
    GeoCoordinate center;
    /// The server's name of the place (most frequent among the photos), empty when it has none.
    QString placeName;
    QString countryCode;
    /// Oldest first; at least `ThenNow::minimumYears`.
    QList<Year> years;

    int itemCount() const;
    QList<qint64> allItems() const;
    /// The photos of the time-lapse and the side-by-side view, one per year, oldest first.
    QList<qint64> covers() const;
    bool operator==(const ThenNowSpot &) const = default;
};

namespace ThenNow {
/// Photos within this distance (metres) count as the same spot.
constexpr double radius = 100.0;
constexpr int minimumYears = 2;
/// The photos of one year compared with the other years' when the matching view is looked for.
constexpr int comparedPerYear = 12;

/// All spots of a library, the best first: most years, then the longest time between first and last, then the most
/// recent. Spots are discs of `radius` around the first photo taken there (oldest photos seed them), so the result does
/// not depend on the order of the rows.
std::vector<ThenNowSpot> spots(const std::vector<LocatedItem> &items, const CalendarContext &calendar = {});
/// The spot around one photo (the viewer's "Then and now"): the photos within `radius` of it, if they span at least two
/// years. The photo itself leads its year. `nearby` may contain more (a box around it from the index).
std::optional<ThenNowSpot> spotAround(const LocatedItem &item, const std::vector<LocatedItem> &nearby,
                                      const CalendarContext &calendar = {});
/// One spot per place name, best first; spots without a name are all kept.
std::vector<ThenNowSpot> distinctPlaces(const std::vector<ThenNowSpot> &spots, int limit);
/// The photos of a year that are compared with the others: the first ones, then evenly spread over the rest.
QList<qint64> compared(const ThenNowSpot::Year &year, int limit = comparedPerYear);
/// The years of a spot with the photos that show the same view first. `distance` compares two photos (smaller is more
/// alike; nothing when either could not be looked at). See Apple TN-2.
ThenNowSpot alignedYears(const ThenNowSpot &spot, std::optional<int> anchorYear, int anchorCandidates,
                         const std::function<std::optional<double>(qint64, qint64)> &distance);
/// "Lisbon · 2014 · 2019 · 2025": the place's name (or `fallback`) and the years, as many as fit in `maximumYears`.
QString title(const ThenNowSpot &spot, const QString &fallback, int maximumYears = 4);
/// The years as shown in a title: all when they fit, else the first ones, "…" and the last.
QStringList yearList(const ThenNowSpot &spot, int maximum = 4);
} // namespace ThenNow

/// The timing of a "Then and now" time-lapse: each year's photo is held, then cross-fades into the next one, with a
/// slow zoom. The player and an export ask it what to show at a time, so they look the same.
struct TimeLapsePlan
{
    /// What is on screen at one moment: photo `from`, with `to` faded in over it by `mix` (0…1), each zoomed.
    struct Moment
    {
        int from = 0;
        int to = 0;
        double mix = 0;
        double fromScale = 1;
        double toScale = 1;
        /// The photo whose caption (year) is shown: the one that is more visible.
        int captioned() const { return mix < 0.5 ? from : to; }
    };

    int count = 0;
    /// Seconds a photo is shown alone.
    double hold = 1.6;
    /// Seconds of the cross-fade into the next one.
    double fade = 0.9;
    /// How much a photo grows while it is shown (1: no zoom, with reduced motion).
    double zoom = 1.06;
    /// Whether the last photo fades back into the first (the player loops; an export does not).
    bool loops = false;

    static TimeLapsePlan make(int count, double hold = 1.6, double fade = 0.9, double zoom = 1.06, bool loops = false);
    /// The plan of the player on screen: a gentle zoom unless motion is reduced, and a dissolve.
    static TimeLapsePlan player(int count, bool reduceMotion);

    double segment() const { return hold + fade; }
    /// Length of one pass. Without looping the last photo is held and does not fade out.
    double duration() const;
    Moment moment(double time) const;
    std::vector<double> frameTimes(int framesPerSecond) const;
};

} // namespace ncp::domain
