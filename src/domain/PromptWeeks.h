// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Weekly photo prompts (Apple §16.7.3, Apple §16.7.3): 52 built-in themes with a one-line hint, the same theme for
// everyone in the same week (counted from the week of 3 January 2024 in the user's calendar), the album a week's
// photos go into, and when the weekly reminder goes out. No server or network is involved.
// Ported from photos-apple: PhotosDomain/WeeklyPrompts.swift.

#pragma once

#include "DateText.h"

#include <QDateTime>
#include <QString>

#include <vector>

namespace ncp::domain {

/// A theme of the weekly photo prompts.
struct PromptTheme
{
    /// Stable, not shown ("reflections").
    QString id;
    QString title;
    /// A short nudge where to look.
    QString hint;
    bool operator==(const PromptTheme &) const = default;
};

/// One week's prompt.
struct WeeklyPrompt
{
    PromptTheme theme;
    /// The week, from its first day (in the user's calendar) to the first day of the next one (exclusive).
    QDateTime weekStart;
    QDateTime weekEnd;
    /// Counts weeks from the week of 3 January 2024; picks the theme and identifies the week.
    int index = 0;

    /// The album the week's photos go into: "Prompt: Reflections". The same theme comes back after a year.
    QString albumName() const;
    bool operator==(const WeeklyPrompt &) const = default;
};

namespace PromptWeeks {
/// The themes in the order the weeks take them: colours, light, subjects and techniques take turns.
std::vector<PromptTheme> themes();
/// The week a date is in: its first day (midnight, the locale's first day of the week) and the next week's first day.
std::pair<QDateTime, QDateTime> week(const QDateTime &date, const CalendarContext &calendar = {});
/// The number of weeks between the epoch week and the week of `date` (negative before it).
int weekIndex(const QDateTime &date, const CalendarContext &calendar = {});
/// This week's prompt.
WeeklyPrompt prompt(const QDateTime &date, const CalendarContext &calendar = {});
/// The prompts of the weeks before this one, newest first, back to the week of `since` (at most `limit`).
std::vector<WeeklyPrompt> history(const QDateTime &since, const QDateTime &now, int limit = 52,
                                  const CalendarContext &calendar = {});
/// When a week's reminder goes out: on the week's sixth day at `minutes` after midnight.
QDateTime reminderDate(const WeeklyPrompt &prompt, int minutes = 10 * 60, const CalendarContext &calendar = {});
struct Reminder
{
    WeeklyPrompt prompt;
    QDateTime date;
};
/// The reminders to schedule from `now`: the coming weeks' reminder dates that are still ahead, without the current
/// week's when photos were already added to it.
std::vector<Reminder> reminders(const QDateTime &now, int weeks, bool currentWeekDone, int minutes = 10 * 60,
                                const CalendarContext &calendar = {});
QString albumName(const PromptTheme &theme);
} // namespace PromptWeeks

} // namespace ncp::domain
