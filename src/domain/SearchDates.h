// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Dates in what people type (SPEC §16.2, Apple §16.2): "2019", "june 2023", "3 march 2021", "2021-03-03",
// "summer 2019", "last summer", "christmas 2022", "easter", "the 90s", "2018 to 2020", "between 2018 and 2020",
// "last week", "3 years ago", "past 10 days", "yesterday", "recently". Month names in English and the user's language.
// Every range is half-open (`end` exclusive) in the context's time zone; seasons follow the hemisphere of the region.
// Ported from photos-apple: PhotosDomain/SearchDates.swift.

#pragma once

#include "DateText.h"
#include "SearchFilter.h"

#include <QStringList>

#include <optional>

namespace ncp::domain::SearchDates {

/// The context the words are read in.
struct Context
{
    QDateTime now = QDateTime::currentDateTime();
    CalendarContext calendar;

    int currentYear() const { return calendar.year(now); }
    bool isSouthern() const;
};

struct Match
{
    QDateTime start;
    QDateTime end;
    QString label;
    /// How many words it took.
    int length = 0;

    SearchFilter filter() const;
};

/// The longest date expression that starts at `index` of the folded `words`.
std::optional<Match> match(const QStringList &words, int index, const Context &context);

/// The same kind of period before (-1) or after (+1) a date chip's range: a year by its length in years, a month by a
/// month, a week by a week, anything else (a season, a holiday) to the same days of another year, keeping its words.
std::optional<SearchFilter> shifted(const QDateTime &start, const QDateTime &end, const QString &label, int step,
                                    const Context &context);
/// A label for a range: a year ("2019"), a month ("June 2023") or the first and last day.
QString describe(const QDateTime &start, const QDateTime &end, const Context &context);

/// Numbers in digits, ordinals ("3rd") or words ("three", "a").
std::optional<int> number(const QString &word);
/// 1…12 for a month name or its abbreviation, in English or the context's language.
std::optional<int> month(const QString &word, const QLocale &locale);
/// The range of a year.
std::optional<std::pair<QDateTime, QDateTime>> yearRange(int year, const Context &context);

} // namespace ncp::domain::SearchDates
