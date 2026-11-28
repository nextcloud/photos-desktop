// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Memories computed locally over the whole index (SPEC §7.12, Apple ME-1…ME-4; constants of the web app,
// `photos-extended-api.md` memories-trip-titles): On this day ("1 year ago"…), trips, the year recap, and the name of
// the album a memory is saved as.
// Ported from photos-apple: PhotosDomain/Memories.swift, MemoryAlbums.swift.

#pragma once

#include "DateText.h"

#include <QList>
#include <QSet>
#include <QString>

#include <optional>
#include <vector>

namespace ncp::domain {

/// What the memory algorithms need to know about an item (a few columns of the index).
struct MemoryItem
{
    qint64 fileId = 0;
    /// Unix seconds.
    double timestamp = 0;
    bool isFavorite = false;
    QString place;
};

struct Memory
{
    enum class Kind { YearsAgo, Trip, YearRecap };
    QString id;
    Kind kind = Kind::Trip;
    /// Years ago (On this day) or the year (recap).
    int number = 0;
    QString title;
    double start = 0;
    double end = 0;
    qint64 cover = 0;
    QList<qint64> items;

    QString kindName() const;
};

namespace Memories {
// Constants of the web app.
constexpr double tripGap = 2 * 86'400;
constexpr int tripMinimum = 8;
constexpr int recapMinimum = 30;
constexpr int recapHighlights = 60;
constexpr int onThisDayWindowDays = 3;
constexpr int onThisDayYears = 20;

struct Window
{
    int yearsAgo = 0;
    double start = 0;
    /// Exclusive.
    double end = 0;
    bool contains(double t) const { return t >= start && t < end; }
};

/// The date ranges that count as "on this day", newest first: ±3 days around today's date in each of the last 20 years.
std::vector<Window> onThisDayWindows(const QDateTime &now, const CalendarContext &calendar = {});
/// Years ago when a date falls within ±3 days of today's month/day in a past year.
std::optional<int> isOnThisDay(double timestamp, const QDateTime &now, const CalendarContext &calendar = {});
/// "1 year ago", "2 years ago"… groups (newest first), cover = first favourite else the middle photo.
std::vector<Memory> onThisDay(const std::vector<MemoryItem> &items, const QDateTime &now, const CalendarContext &calendar = {});
QString yearsAgoTitle(int years);
/// Trips: runs without a gap > 2 days, at least 8 photos, most recent first, titled by their places.
std::vector<Memory> trips(std::vector<MemoryItem> items, const CalendarContext &calendar = {});
/// Most frequent place, plus the second if it has at least half as many photos ("A & B"); else the date range.
QString tripTitle(const std::vector<MemoryItem> &cluster, const CalendarContext &calendar = {});
/// The newest year with ≥ 30 photos (or `year`); 60 highlights, favourites first, then evenly per month.
std::optional<Memory> yearRecap(const std::vector<MemoryItem> &items, std::optional<int> year = std::nullopt,
                                const CalendarContext &calendar = {});
/// The date line under a memory's title, or nothing when the title already is that date.
std::optional<QString> dateLine(const Memory &memory, const CalendarContext &calendar = {});
/// The name of the album a memory is saved as: the trip's or recap's title, On this day by its dates; " (2)"… when
/// taken; a slash becomes a dash.
QString albumName(const Memory &memory, const QSet<QString> &existing, const CalendarContext &calendar = {});
} // namespace Memories

} // namespace ncp::domain
