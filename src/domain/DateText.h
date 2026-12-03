// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// One way to write a date or a range of dates, used wherever the app shows "when" (memories, trips, search chips),
// and the calendar arithmetic the search and memory algorithms share (a time zone and a locale instead of Foundation's
// `Calendar`).
// Ported from photos-apple: PhotosDomain/DeepLink.swift (`DateRangeLabel`).

#pragma once

#include <QDateTime>
#include <QLocale>
#include <QString>
#include <QTimeZone>

#include <optional>

namespace ncp::domain {

/// The calendar a computation runs in: a time zone and a locale (month names, first day of the week, region).
struct CalendarContext
{
    QTimeZone zone = QTimeZone::systemTimeZone();
    QLocale locale;

    QDateTime inZone(const QDateTime &value) const { return value.toTimeZone(zone); }
    QDateTime fromSeconds(double seconds) const;
    /// Midnight of a day; nothing for days that do not exist (31 February).
    std::optional<QDateTime> date(int year, int month, int day) const;
    QDateTime startOfDay(const QDateTime &value) const;
    int year(const QDateTime &value) const { return inZone(value).date().year(); }
    int month(const QDateTime &value) const { return inZone(value).date().month(); }
};

namespace DateText {
/// The locale's long date format without the weekday; `abbreviated` months ("Nov"), with or without the year.
QString dateFormat(const QLocale &locale, bool abbreviated, bool withYear);
/// The locale's long date format with the weekday and without the year ("dddd, d. MMMM", "dddd, MMMM d").
QString weekdayDateFormat(const QLocale &locale);
/// "24 Nov 2013" (in the locale's order).
QString shortDate(const QDateTime &value, const CalendarContext &calendar);
/// "3 March 2021".
QString dayLabel(const QDateTime &value, const CalendarContext &calendar);
/// "June 2023".
QString monthLabel(const QDateTime &value, const CalendarContext &calendar);
} // namespace DateText

namespace DateRangeLabel {
/// `end` is inclusive. Same day: "24 Nov 2013"; same year: "25 Nov – 26 Nov 2024"; else both dates in full.
QString string(const QDateTime &start, const QDateTime &end, const CalendarContext &calendar = {});
/// For a half-open range (`end` exclusive, e.g. search date filters).
QString forRange(const QDateTime &start, const QDateTime &endExclusive, const CalendarContext &calendar = {});
} // namespace DateRangeLabel

} // namespace ncp::domain
