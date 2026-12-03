// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// A year in numbers, "Wrapped" style (SPEC-2026-11-27 §7.1 → Apple §15.1 MF-3), computed on this computer from the
// local index. Every number is true: a card whose number would be zero or meaningless is left out rather than padded.
// Ported from photos-apple: PhotosDomain/YearInReview.swift.

#pragma once

#include "DateText.h"
#include "FilmTravel.h"

#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

#include <optional>
#include <vector>

namespace ncp::domain {

/// What the year in review needs to know about one photo or video.
struct YearReviewItem
{
    qint64 fileId = 0;
    /// Unix seconds.
    double date = 0;
    bool isVideo = false;
    bool isFavorite = false;
    std::optional<GeoPoint> location;
    QString place;
    QString country;
    /// Named people (unnamed Recognize clusters are left out by the store).
    QStringList people;
    /// Labels recognised on the device (English words); none on this platform yet.
    QSet<QString> labels;
};

struct YearInReview
{
    struct Count
    {
        QString name;
        int count = 0;
        /// A photo of them (the favourite one, else the first photo).
        qint64 cover = 0;
    };
    struct Day
    {
        /// Midnight of the day.
        QDateTime date;
        int count = 0;
        qint64 cover = 0;
    };
    struct Streak
    {
        int days = 0;
        QDateTime start;
        QDateTime end;
    };
    struct First
    {
        double date = 0;
        qint64 fileId = 0;
    };
    struct Month
    {
        /// 1…12.
        int month = 0;
        int count = 0;
        bool operator==(const Month &) const = default;
    };

    /// One swipeable card.
    enum class Card { Intro, BusiestDay, TopMonth, Streak, Travel, People, Pets, FirstSnow, FirstBeach, Favorites, BestOf };

    int year = 0;
    int photos = 0;
    int videos = 0;
    int favorites = 0;
    /// Days with at least one photo.
    int activeDays = 0;
    std::optional<Day> busiestDay;
    /// The month with the most photos.
    std::optional<Month> topMonth;
    /// Items per month, January first (12 numbers).
    QList<int> months;
    std::optional<Streak> longestStreak;
    TravelStats travel;
    QList<Count> people;
    /// "dog", "cat": in how many photos.
    QList<Count> pets;
    std::optional<First> firstSnow;
    std::optional<First> firstBeach;
    /// Up to nine photos: favourites first, then spread over the year.
    QList<qint64> bestOf;
    std::optional<qint64> cover;

    /// A year needs this many photos for a review (the recap's minimum).
    static constexpr int minimumItems = 30;
    static constexpr int bestOfCount = 9;
    static constexpr int peopleShown = 5;
    static const QStringList &petLabels();
    static const QSet<QString> &snowLabels();
    static const QSet<QString> &beachLabels();

    /// Computes the review of `year` from its items. `hiddenPeople` (hidden on this computer) are not named.
    YearInReview(int year, const std::vector<YearReviewItem> &items, const QSet<QString> &hiddenPeople = {},
                 const CalendarContext &calendar = {});

    /// The cards worth showing, in order.
    QList<Card> cards() const;
    /// The year whose review the library offers around New Year: in December the year that is ending, in January the
    /// one that just ended; nothing otherwise.
    static std::optional<int> seasonalYear(const QDateTime &now, const CalendarContext &calendar = {});
    static QString cardName(Card card);
};

} // namespace ncp::domain
