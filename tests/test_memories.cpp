// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The memory engine (SPEC §7.12). Cases ported from photos-apple: PhotosDomainTests/DiscoverAlgorithmTests.swift
// (MemoriesTests), MemoryAlbumTests.swift.

#include "domain/Memories.h"

#include <QCoreApplication>
#include <QTest>

using namespace ncp::domain;
using namespace Qt::StringLiterals;

static CalendarContext utc(const QLocale &locale = QLocale(QLocale::English, QLocale::UnitedStates))
{
    return CalendarContext{QTimeZone::UTC, locale};
}

static QDateTime day(int y, int m, int d, int h = 12)
{
    return QDateTime(QDate(y, m, d), QTime(h, 0), QTimeZone::UTC);
}

static MemoryItem photo(qint64 id, const QDateTime &date, const QString &place = {}, bool favorite = false)
{
    return MemoryItem{id, double(date.toSecsSinceEpoch()), favorite, place};
}

static QList<qint64> ids(const QList<qint64> &list)
{
    return list;
}

class TestMemories : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void onThisDayGroupsByYearsAgo()
    {
        const auto now = day(2026, 11, 22);
        const std::vector<MemoryItem> items{photo(1, day(2025, 11, 21)), photo(2, day(2025, 11, 25), {}, true),
                                            photo(3, day(2020, 11, 19)), photo(4, day(2025, 11, 30))};
        const auto memories = Memories::onThisDay(items, now, utc());
        QCOMPARE(memories.size(), size_t(2));
        QCOMPARE(memories[0].kind, Memory::Kind::YearsAgo);
        QCOMPARE(memories[0].number, 1);
        QCOMPARE(memories[1].number, 6);
        QCOMPARE(memories[0].items, ids({1, 2}));
        QCOMPARE(memories[0].cover, qint64(2)); // favourite
        QCOMPARE(Memories::isOnThisDay(double(day(2020, 11, 19).toSecsSinceEpoch()), now, utc()), std::optional(6));
        QCOMPARE(Memories::isOnThisDay(double(day(2025, 11, 30).toSecsSinceEpoch()), now, utc()), std::nullopt);
        QCOMPARE(Memories::onThisDayWindows(now, utc()).size(), size_t(Memories::onThisDayYears));
    }

    void tripsNeedEightPhotosWithoutTwoDayGaps()
    {
        std::vector<MemoryItem> items;
        for (int i = 0; i < 8; ++i)
            items.push_back(photo(i, day(2026, 6, 1 + i / 4, 10 + i), i < 5 ? u"Lisbon"_s : u"Porto"_s));
        items.push_back(photo(100, day(2026, 6, 10))); // gap > 2 days: own cluster, too small
        const auto trips = Memories::trips(items);
        QCOMPARE(trips.size(), size_t(1));
        QCOMPARE(trips[0].title, u"Lisbon & Porto"_s);
        QCOMPARE(trips[0].items.size(), 8);
    }

    void yearsAgoTitlesUsePluralForms()
    {
        // The English plural forms come from photos_en.ts in the app; here the source text with %n filled in.
        QCOMPARE(Memories::yearsAgoTitle(3), QCoreApplication::translate("Memories", "%n year(s) ago", "Title of an On this day memory.", 3));
        QVERIFY(Memories::yearsAgoTitle(1).startsWith(u"1 year"_s));
        const auto memories = Memories::onThisDay({photo(1, day(2025, 11, 21))}, day(2026, 11, 22), utc());
        QCOMPARE(memories.size(), size_t(1));
        QCOMPARE(memories[0].title, Memories::yearsAgoTitle(1));
    }

    /// A trip without places is titled by its dates; the card must not show the same date again below the title.
    void dateLineIsLeftOutWhenTheTitleIsTheDate()
    {
        const auto german = utc(QLocale(QLocale::German, QLocale::Germany));
        std::vector<MemoryItem> undated, placed;
        for (int i = 0; i < 8; ++i) {
            undated.push_back(photo(i, day(2026, 11, 22, 8 + i)));
            placed.push_back(photo(i, day(2026, 11, 22, 8 + i), u"Lisbon"_s));
        }
        const auto trip = Memories::trips(undated, german).at(0);
        QCOMPARE(trip.title, DateRangeLabel::string(german.fromSeconds(trip.start), german.fromSeconds(trip.end), german));
        QCOMPARE(Memories::dateLine(trip, german), std::nullopt);
        const auto named = Memories::trips(placed, german).at(0);
        QCOMPARE(named.title, u"Lisbon"_s);
        QCOMPARE(Memories::dateLine(named, german),
                 std::optional(DateRangeLabel::string(german.fromSeconds(named.start), german.fromSeconds(named.end), german)));
    }

    void recapPicksNewestYearWithThirtyPhotos()
    {
        std::vector<MemoryItem> items;
        for (int i = 0; i < 40; ++i)
            items.push_back(photo(i, day(2025, 1 + i % 12, 1 + i % 28), {}, i == 5));
        for (int i = 0; i < 10; ++i)
            items.push_back(photo(100 + i, day(2026, 1, 1 + i)));
        const auto recap = Memories::yearRecap(items, std::nullopt, utc());
        QVERIFY(recap);
        QCOMPARE(recap->kind, Memory::Kind::YearRecap);
        QCOMPARE(recap->number, 2025);
        QVERIFY(recap->items.contains(5));
        QVERIFY(recap->items.size() <= Memories::recapHighlights);
        QVERIFY(!Memories::yearRecap(items, 2026, utc()));
    }

    void dateRangeLabels()
    {
        const auto us = utc();
        QCOMPARE(DateRangeLabel::string(day(2013, 11, 24), day(2013, 11, 24, 18), us), u"Nov 24, 2013"_s);
        QCOMPARE(DateRangeLabel::string(day(2024, 11, 25), day(2024, 11, 26), us), u"Nov 25 – Nov 26, 2024"_s);
        QCOMPARE(DateRangeLabel::string(day(2023, 12, 30), day(2024, 1, 2), us), u"Dec 30, 2023 – Jan 2, 2024"_s);
        const auto gb = utc(QLocale(QLocale::English, QLocale::UnitedKingdom));
        QCOMPARE(DateRangeLabel::string(day(2024, 11, 25), day(2024, 11, 26), gb), u"25 Nov – 26 Nov 2024"_s);
    }
};

/// The album a memory is saved as (Apple ME-4).
class TestMemoryAlbums : public QObject
{
    Q_OBJECT

    static Memory memory(Memory::Kind kind, const QString &title)
    {
        Memory m;
        m.id = u"m"_s;
        m.kind = kind;
        m.title = title;
        m.start = double(day(2025, 11, 20).toSecsSinceEpoch());
        m.end = double(day(2025, 11, 26).toSecsSinceEpoch());
        m.cover = 1;
        m.items = {1, 2};
        return m;
    }

private Q_SLOTS:
    void tripsAndRecapsKeepTheirTitleOnThisDayItsDates()
    {
        QCOMPARE(Memories::albumName(memory(Memory::Kind::Trip, u"Lisbon & Porto"_s), {}, utc()), u"Lisbon & Porto"_s);
        QCOMPARE(Memories::albumName(memory(Memory::Kind::YearRecap, u"2025 in review"_s), {}), u"2025 in review"_s);
        const auto onThisDay = memory(Memory::Kind::YearsAgo, u"1 year ago"_s);
        QCOMPARE(Memories::albumName(onThisDay, {}, utc()),
                 DateRangeLabel::string(utc().fromSeconds(onThisDay.start), utc().fromSeconds(onThisDay.end), utc()));
    }

    void takenNamesGetANumberAndSlashesADash()
    {
        const auto trip = memory(Memory::Kind::Trip, u"Lisbon & Porto"_s);
        QCOMPARE(Memories::albumName(trip, {u"Lisbon & Porto"_s}), u"Lisbon & Porto (2)"_s);
        QCOMPARE(Memories::albumName(trip, {u"Lisbon & Porto"_s, u"Lisbon & Porto (2)"_s}), u"Lisbon & Porto (3)"_s);
        QCOMPARE(Memories::albumName(memory(Memory::Kind::Trip, u"12/3/2024 – 15/3/2024"_s), {}), u"12-3-2024 – 15-3-2024"_s);
        QCOMPARE(Memories::albumName(memory(Memory::Kind::Trip, u" / "_s), {}), u"-"_s);
    }
};

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    int status = 0;
    {
        TestMemories test;
        status |= QTest::qExec(&test, argc, argv);
    }
    {
        TestMemoryAlbums test;
        status |= QTest::qExec(&test, argc, argv);
    }
    return status;
}

#include "test_memories.moc"
