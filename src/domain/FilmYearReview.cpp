// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosDomain/YearInReview.swift.

#include "FilmYearReview.h"

#include <QMap>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace ncp::domain {

namespace {
qint64 coverOf(const std::vector<const YearReviewItem *> &items)
{
    for (const auto *item : items) {
        if (item->isFavorite && !item->isVideo)
            return item->fileId;
    }
    for (const auto *item : items) {
        if (!item->isVideo)
            return item->fileId;
    }
    return items[items.size() / 2]->fileId;
}

QList<YearInReview::Count> ranked(const QMap<QString, std::vector<const YearReviewItem *>> &groups)
{
    QList<YearInReview::Count> result;
    for (auto it = groups.cbegin(); it != groups.cend(); ++it)
        result.append({it.key(), int(it.value().size()), coverOf(it.value())});
    std::stable_sort(result.begin(), result.end(), [](const YearInReview::Count &a, const YearInReview::Count &b) {
        return a.count != b.count ? a.count > b.count : a.name < b.name;
    });
    return result;
}

QList<qint64> spread(const std::vector<const YearReviewItem *> &items, int count)
{
    QList<qint64> result;
    if (int(items.size()) <= count) {
        for (const auto *item : items)
            result.append(item->fileId);
        return result;
    }
    for (int i = 0; i < count; ++i)
        result.append(items[size_t(i) * items.size() / size_t(count)]->fileId);
    return result;
}

bool intersects(const QSet<QString> &a, const QSet<QString> &b)
{
    return std::any_of(a.cbegin(), a.cend(), [&](const QString &value) { return b.contains(value); });
}
} // namespace

const QStringList &YearInReview::petLabels()
{
    static const QStringList labels{u"dog"_s, u"cat"_s};
    return labels;
}

const QSet<QString> &YearInReview::snowLabels()
{
    static const QSet<QString> labels{u"snow"_s, u"snowman"_s, u"snowboarding"_s, u"skiing"_s, u"blizzard"_s};
    return labels;
}

const QSet<QString> &YearInReview::beachLabels()
{
    static const QSet<QString> labels{u"beach"_s, u"seashore"_s, u"shore"_s};
    return labels;
}

YearInReview::YearInReview(int year_, const std::vector<YearReviewItem> &items, const QSet<QString> &hiddenPeople,
                           const CalendarContext &calendar)
    : year(year_)
{
    std::vector<const YearReviewItem *> sorted;
    for (const auto &item : items) {
        if (calendar.year(calendar.fromSeconds(item.date)) == year)
            sorted.push_back(&item);
    }
    std::stable_sort(sorted.begin(), sorted.end(), [](const auto *a, const auto *b) { return a->date < b->date; });
    for (const auto *item : sorted) {
        (item->isVideo ? videos : photos) += 1;
        if (item->isFavorite)
            favorites += 1;
    }

    // Days, the busiest one and the longest run of consecutive days.
    QMap<QDateTime, std::vector<const YearReviewItem *>> byDay;
    for (const auto *item : sorted)
        byDay[calendar.startOfDay(calendar.fromSeconds(item->date))].push_back(item);
    activeDays = int(byDay.size());
    for (auto it = byDay.cbegin(); it != byDay.cend(); ++it) {
        // The most photos; on a tie the earlier day.
        if (!busiestDay || int(it.value().size()) > busiestDay->count)
            busiestDay = Day{it.key(), int(it.value().size()), coverOf(it.value())};
    }
    const QList<QDateTime> days = byDay.keys();
    if (!days.isEmpty()) {
        Streak best{1, days.first(), days.first()};
        QDateTime start = days.first();
        int length = 1;
        for (qsizetype i = 1; i < days.size(); ++i) {
            if (calendar.inZone(days[i - 1]).date().daysTo(calendar.inZone(days[i]).date()) == 1) {
                length += 1;
            } else {
                length = 1;
                start = days[i];
            }
            if (length > best.days)
                best = Streak{length, start, days[i]};
        }
        longestStreak = best;
    }

    QMap<int, int> byMonth;
    for (const auto *item : sorted)
        byMonth[calendar.month(calendar.fromSeconds(item->date))] += 1;
    for (int month = 1; month <= 12; ++month)
        months.append(byMonth.value(month));
    for (auto it = byMonth.cbegin(); it != byMonth.cend(); ++it) {
        if (!topMonth || it.value() > topMonth->count)
            topMonth = Month{it.key(), it.value()};
    }

    std::vector<TravelStats::Sample> samples;
    for (const auto *item : sorted)
        samples.push_back({item->location, item->date, item->place, item->country});
    travel = TravelStats(samples);

    QMap<QString, std::vector<const YearReviewItem *>> byPerson;
    for (const auto *item : sorted) {
        const QSet<QString> names(item->people.cbegin(), item->people.cend());
        for (const auto &name : names) {
            bool numeric = false;
            name.toLongLong(&numeric);
            if (!hiddenPeople.contains(name) && !numeric && !name.isEmpty())
                byPerson[name].push_back(item);
        }
    }
    people = ranked(byPerson).mid(0, peopleShown);

    QMap<QString, std::vector<const YearReviewItem *>> byPet;
    for (const auto *item : sorted) {
        for (const auto &pet : petLabels()) {
            if (item->labels.contains(pet))
                byPet[pet].push_back(item);
        }
    }
    pets = ranked(byPet);

    for (const auto *item : sorted) {
        if (!firstSnow && intersects(item->labels, snowLabels()))
            firstSnow = First{item->date, item->fileId};
        if (!firstBeach && intersects(item->labels, beachLabels()))
            firstBeach = First{item->date, item->fileId};
    }

    // Favourite photos first (spread over the year), then photos spread evenly over the months.
    std::vector<const YearReviewItem *> stills;
    std::vector<const YearReviewItem *> favourites;
    for (const auto *item : sorted) {
        if (item->isVideo)
            continue;
        stills.push_back(item);
        if (item->isFavorite)
            favourites.push_back(item);
    }
    bestOf = spread(favourites, bestOfCount);
    if (bestOf.size() < bestOfCount) {
        const QSet<qint64> taken(bestOf.cbegin(), bestOf.cend());
        std::vector<const YearReviewItem *> rest;
        for (const auto *item : stills) {
            if (!taken.contains(item->fileId))
                rest.push_back(item);
        }
        bestOf += spread(rest, bestOfCount - int(bestOf.size()));
    }
    if (!bestOf.isEmpty())
        cover = bestOf.first();
}

QList<YearInReview::Card> YearInReview::cards() const
{
    QList<Card> result{Card::Intro};
    if (busiestDay && busiestDay->count >= 5)
        result.append(Card::BusiestDay);
    if (topMonth && activeDays >= 10)
        result.append(Card::TopMonth);
    if (longestStreak && longestStreak->days >= 3)
        result.append(Card::Streak);
    if (travel.places.size() >= 2 || travel.countries.size() >= 2 || travel.kilometres >= 50)
        result.append(Card::Travel);
    if (!people.isEmpty())
        result.append(Card::People);
    if (std::any_of(pets.cbegin(), pets.cend(), [](const Count &pet) { return pet.count >= 3; }))
        result.append(Card::Pets);
    if (firstSnow)
        result.append(Card::FirstSnow);
    if (firstBeach)
        result.append(Card::FirstBeach);
    if (favorites > 0)
        result.append(Card::Favorites);
    if (bestOf.size() >= 4)
        result.append(Card::BestOf);
    return result;
}

std::optional<int> YearInReview::seasonalYear(const QDateTime &now, const CalendarContext &calendar)
{
    const QDate date = calendar.inZone(now).date();
    if (date.month() == 12)
        return date.year();
    if (date.month() == 1)
        return date.year() - 1;
    return std::nullopt;
}

QString YearInReview::cardName(Card card)
{
    switch (card) {
    case Card::Intro: return u"intro"_s;
    case Card::BusiestDay: return u"busiestDay"_s;
    case Card::TopMonth: return u"topMonth"_s;
    case Card::Streak: return u"streak"_s;
    case Card::Travel: return u"travel"_s;
    case Card::People: return u"people"_s;
    case Card::Pets: return u"pets"_s;
    case Card::FirstSnow: return u"firstSnow"_s;
    case Card::FirstBeach: return u"firstBeach"_s;
    case Card::Favorites: return u"favorites"_s;
    case Card::BestOf: return u"bestOf"_s;
    }
    return {};
}

} // namespace ncp::domain
