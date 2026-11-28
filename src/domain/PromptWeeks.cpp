// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosDomain/WeeklyPrompts.swift.

#include "PromptWeeks.h"

#include <QCoreApplication>

#include <cmath>

namespace ncp::domain {

namespace {

struct Text
{
    const char *source;
    const char *comment;
};

struct ThemeEntry
{
    const char *id;
    Text title;
    Text hint;
};

// The themes in the order the weeks take them: colours, light, subjects and techniques take turns.
const ThemeEntry themeTable[] = {
        {"reflections", QT_TRANSLATE_NOOP3("WeeklyPrompts", "Reflections", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "Mirrors, puddles, shop windows, a spoon.", "Hint of the weekly photo prompt Reflections.")},
        {"something-blue", QT_TRANSLATE_NOOP3("WeeklyPrompts", "Something Blue", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "Sky, jeans, a door, a mug — any blue will do.", "Hint of the weekly photo prompt Something Blue.")},
        {"hands", QT_TRANSLATE_NOOP3("WeeklyPrompts", "Hands", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "Hands at work, at rest, holding on.", "Hint of the weekly photo prompt Hands.")},
        {"morning-light", QT_TRANSLATE_NOOP3("WeeklyPrompts", "Morning Light", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "The first hour of the day, low and golden.", "Hint of the weekly photo prompt Morning Light.")},
        {"doors", QT_TRANSLATE_NOOP3("WeeklyPrompts", "Doors", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "Old, painted, open, closed, your own.", "Hint of the weekly photo prompt Doors.")},
        {"something-you-made", QT_TRANSLATE_NOOP3("WeeklyPrompts", "Something You Made", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "A meal, a drawing, a repair, a mess.", "Hint of the weekly photo prompt Something You Made.")},
        {"shadows", QT_TRANSLATE_NOOP3("WeeklyPrompts", "Shadows", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "Let the shadow be the subject.", "Hint of the weekly photo prompt Shadows.")},
        {"red", QT_TRANSLATE_NOOP3("WeeklyPrompts", "Red", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "One spot of red in a quiet picture.", "Hint of the weekly photo prompt Red.")},
        {"close-up", QT_TRANSLATE_NOOP3("WeeklyPrompts", "Close-Up", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "Get closer than feels right.", "Hint of the weekly photo prompt Close-Up.")},
        {"through-a-window", QT_TRANSLATE_NOOP3("WeeklyPrompts", "Through a Window", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "Inside looking out, or outside looking in.", "Hint of the weekly photo prompt Through a Window.")},
        {"patterns", QT_TRANSLATE_NOOP3("WeeklyPrompts", "Patterns", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "Tiles, leaves, bricks, a crowd.", "Hint of the weekly photo prompt Patterns.")},
        {"a-small-joy", QT_TRANSLATE_NOOP3("WeeklyPrompts", "A Small Joy", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "Whatever made you smile today.", "Hint of the weekly photo prompt A Small Joy.")},
        {"green", QT_TRANSLATE_NOOP3("WeeklyPrompts", "Green", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "Moss, a leaf, a traffic light.", "Hint of the weekly photo prompt Green.")},
        {"symmetry", QT_TRANSLATE_NOOP3("WeeklyPrompts", "Symmetry", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "Find the middle and stand in it.", "Hint of the weekly photo prompt Symmetry.")},
        {"home", QT_TRANSLATE_NOOP3("WeeklyPrompts", "Home", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "A corner of home you never photograph.", "Hint of the weekly photo prompt Home.")},
        {"motion", QT_TRANSLATE_NOOP3("WeeklyPrompts", "Motion", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "Something moving — sharp or blurred.", "Hint of the weekly photo prompt Motion.")},
        {"textures", QT_TRANSLATE_NOOP3("WeeklyPrompts", "Textures", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "Bark, wool, rust, bread crust.", "Hint of the weekly photo prompt Textures.")},
        {"yellow", QT_TRANSLATE_NOOP3("WeeklyPrompts", "Yellow", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "Lemons, lines on the road, a raincoat.", "Hint of the weekly photo prompt Yellow.")},
        {"look-up", QT_TRANSLATE_NOOP3("WeeklyPrompts", "Look Up", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "Ceilings, treetops, sky between buildings.", "Hint of the weekly photo prompt Look Up.")},
        {"something-old", QT_TRANSLATE_NOOP3("WeeklyPrompts", "Something Old", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "Worn, faded, loved for years.", "Hint of the weekly photo prompt Something Old.")},
        {"silhouettes", QT_TRANSLATE_NOOP3("WeeklyPrompts", "Silhouettes", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "Put the light behind it.", "Hint of the weekly photo prompt Silhouettes.")},
        {"street-life", QT_TRANSLATE_NOOP3("WeeklyPrompts", "Street Life", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "Your street, ten minutes, no plan.", "Hint of the weekly photo prompt Street Life.")},
        {"circles", QT_TRANSLATE_NOOP3("WeeklyPrompts", "Circles", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "Wheels, plates, clocks, the moon.", "Hint of the weekly photo prompt Circles.")},
        {"water", QT_TRANSLATE_NOOP3("WeeklyPrompts", "Water", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "A river, a glass, rain on the window.", "Hint of the weekly photo prompt Water.")},
        {"the-view-from-here", QT_TRANSLATE_NOOP3("WeeklyPrompts", "The View From Here", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "Exactly what you see right now.", "Hint of the weekly photo prompt The View From Here.")},
        {"orange", QT_TRANSLATE_NOOP3("WeeklyPrompts", "Orange", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "Sunsets, fruit, safety vests.", "Hint of the weekly photo prompt Orange.")},
        {"stairs", QT_TRANSLATE_NOOP3("WeeklyPrompts", "Stairs", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "Up, down, spiral, steep.", "Hint of the weekly photo prompt Stairs.")},
        {"breakfast", QT_TRANSLATE_NOOP3("WeeklyPrompts", "Breakfast", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "The first meal, before it's gone.", "Hint of the weekly photo prompt Breakfast.")},
        {"leading-lines", QT_TRANSLATE_NOOP3("WeeklyPrompts", "Leading Lines", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "Roads, rails, fences that pull the eye in.", "Hint of the weekly photo prompt Leading Lines.")},
        {"tiny-things", QT_TRANSLATE_NOOP3("WeeklyPrompts", "Tiny Things", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "Something smaller than your thumb.", "Hint of the weekly photo prompt Tiny Things.")},
        {"black-and-white", QT_TRANSLATE_NOOP3("WeeklyPrompts", "Black and White", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "Look for light and shape, not colour.", "Hint of the weekly photo prompt Black and White.")},
        {"signs", QT_TRANSLATE_NOOP3("WeeklyPrompts", "Signs and Letters", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "Words in the wild.", "Hint of the weekly photo prompt Signs and Letters.")},
        {"sky", QT_TRANSLATE_NOOP3("WeeklyPrompts", "Sky", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "The same sky, twice a day.", "Hint of the weekly photo prompt Sky.")},
        {"from-above", QT_TRANSLATE_NOOP3("WeeklyPrompts", "From Above", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "Hold the camera straight down.", "Hint of the weekly photo prompt From Above.")},
        {"flowers", QT_TRANSLATE_NOOP3("WeeklyPrompts", "Flowers", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "In a vase, a garden, a crack in the pavement.", "Hint of the weekly photo prompt Flowers.")},
        {"night", QT_TRANSLATE_NOOP3("WeeklyPrompts", "After Dark", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "Lamps, windows, the glow of a screen.", "Hint of the weekly photo prompt After Dark.")},
        {"something-new", QT_TRANSLATE_NOOP3("WeeklyPrompts", "Something New", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "A first time, a new thing, a fresh start.", "Hint of the weekly photo prompt Something New.")},
        {"frame-in-a-frame", QT_TRANSLATE_NOOP3("WeeklyPrompts", "Frame in a Frame", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "An arch, a doorway, branches around the view.", "Hint of the weekly photo prompt Frame in a Frame.")},
        {"animals", QT_TRANSLATE_NOOP3("WeeklyPrompts", "Animals", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "Pets, birds, a snail on the path.", "Hint of the weekly photo prompt Animals.")},
        {"pink", QT_TRANSLATE_NOOP3("WeeklyPrompts", "Pink", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "Blossoms, candy, a sunset's last minutes.", "Hint of the weekly photo prompt Pink.")},
        {"wheels", QT_TRANSLATE_NOOP3("WeeklyPrompts", "Wheels", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "Bikes, buses, a pram, a skateboard.", "Hint of the weekly photo prompt Wheels.")},
        {"contrast", QT_TRANSLATE_NOOP3("WeeklyPrompts", "Contrast", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "Light against dark, old against new.", "Hint of the weekly photo prompt Contrast.")},
        {"self-portrait", QT_TRANSLATE_NOOP3("WeeklyPrompts", "Self-Portrait", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "You, without your face if you like.", "Hint of the weekly photo prompt Self-Portrait.")},
        {"books", QT_TRANSLATE_NOOP3("WeeklyPrompts", "Books", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "On a shelf, in a hand, in a pile.", "Hint of the weekly photo prompt Books.")},
        {"golden-hour", QT_TRANSLATE_NOOP3("WeeklyPrompts", "Golden Hour", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "The hour before sunset.", "Hint of the weekly photo prompt Golden Hour.")},
        {"curves", QT_TRANSLATE_NOOP3("WeeklyPrompts", "Curves", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "Nothing straight this week.", "Hint of the weekly photo prompt Curves.")},
        {"weather", QT_TRANSLATE_NOOP3("WeeklyPrompts", "Weather", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "Whatever it's doing out there.", "Hint of the weekly photo prompt Weather.")},
        {"numbers", QT_TRANSLATE_NOOP3("WeeklyPrompts", "Numbers", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "House numbers, clocks, price tags.", "Hint of the weekly photo prompt Numbers.")},
        {"white", QT_TRANSLATE_NOOP3("WeeklyPrompts", "White", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "Snow, paper, steam, a quiet wall.", "Hint of the weekly photo prompt White.")},
        {"music", QT_TRANSLATE_NOOP3("WeeklyPrompts", "Music", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "Instruments, headphones, someone singing.", "Hint of the weekly photo prompt Music.")},
        {"minimal", QT_TRANSLATE_NOOP3("WeeklyPrompts", "Less Is More", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "One subject, lots of empty space.", "Hint of the weekly photo prompt Less Is More.")},
        {"together", QT_TRANSLATE_NOOP3("WeeklyPrompts", "Together", "Weekly photo prompt theme."),
         QT_TRANSLATE_NOOP3("WeeklyPrompts", "Two or more of anything — or anyone.", "Hint of the weekly photo prompt Together.")},
};

QString translated(const Text &text)
{
    return QCoreApplication::translate("WeeklyPrompts", text.source, text.comment);
}

} // namespace

QString WeeklyPrompt::albumName() const
{
    return PromptWeeks::albumName(theme);
}

namespace PromptWeeks {

std::vector<PromptTheme> themes()
{
    std::vector<PromptTheme> result;
    for (const auto &entry : themeTable)
        result.push_back({QString::fromLatin1(entry.id), translated(entry.title), translated(entry.hint)});
    return result;
}

std::pair<QDateTime, QDateTime> week(const QDateTime &date, const CalendarContext &calendar)
{
    const QDate day = calendar.inZone(date).date();
    const int first = int(calendar.locale.firstDayOfWeek());
    const int back = (day.dayOfWeek() - first + 7) % 7;
    const QDate startDay = day.addDays(-back);
    return {QDateTime(startDay, QTime(0, 0), calendar.zone), QDateTime(startDay.addDays(7), QTime(0, 0), calendar.zone)};
}

int weekIndex(const QDateTime &date, const CalendarContext &calendar)
{
    const QDateTime epoch(QDate(2024, 1, 3), QTime(12, 0), calendar.zone);
    const QDate start = week(epoch, calendar).first.date();
    const QDate current = week(date, calendar).first.date();
    // Whole calendar days, so a week across a daylight saving change still counts as one.
    return int(std::floor(double(start.daysTo(current)) / 7));
}

WeeklyPrompt prompt(const QDateTime &date, const CalendarContext &calendar)
{
    const int index = weekIndex(date, calendar);
    constexpr int count = int(std::size(themeTable));
    const auto &entry = themeTable[((index % count) + count) % count];
    const auto [start, end] = week(date, calendar);
    return WeeklyPrompt{{QString::fromLatin1(entry.id), translated(entry.title), translated(entry.hint)}, start, end, index};
}

std::vector<WeeklyPrompt> history(const QDateTime &since, const QDateTime &now, int limit, const CalendarContext &calendar)
{
    const WeeklyPrompt current = prompt(now, calendar);
    const int first = weekIndex(since, calendar);
    std::vector<WeeklyPrompt> result;
    QDateTime date = current.weekStart;
    while (int(result.size()) < limit) {
        const QDateTime previous = QDateTime(date.date().addDays(-1), QTime(12, 0), calendar.zone);
        const WeeklyPrompt entry = prompt(previous, calendar);
        if (entry.index < first || entry.index >= current.index)
            break;
        result.push_back(entry);
        date = entry.weekStart;
    }
    return result;
}

QDateTime reminderDate(const WeeklyPrompt &prompt, int minutes, const CalendarContext &calendar)
{
    const QDate day = calendar.inZone(prompt.weekStart).date().addDays(5);
    return QDateTime(day, QTime(minutes / 60, minutes % 60), calendar.zone);
}

std::vector<Reminder> reminders(const QDateTime &now, int weeks, bool currentWeekDone, int minutes, const CalendarContext &calendar)
{
    std::vector<Reminder> result;
    QDateTime date = now;
    for (int offset = 0; offset < weeks; ++offset) {
        const WeeklyPrompt entry = prompt(date, calendar);
        const QDateTime fire = reminderDate(entry, minutes, calendar);
        if (fire > now && !(offset == 0 && currentWeekDone))
            result.push_back({entry, fire});
        date = QDateTime(calendar.inZone(entry.weekStart).date().addDays(7), QTime(12, 0), calendar.zone);
    }
    return result;
}

QString albumName(const PromptTheme &theme)
{
    return QCoreApplication::translate("WeeklyPrompts", "Prompt: %1",
                                       "Name of the album the photos of a weekly photo prompt go into; %1 is the theme, "
                                       "e.g. Prompt: Reflections.")
        .arg(theme.title);
}

} // namespace PromptWeeks

} // namespace ncp::domain
