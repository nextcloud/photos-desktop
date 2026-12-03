// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Searches typed in words, suggestions, forgiving matching and the command palette (SPEC §7.7, §16.2).
// Cases ported from photos-apple: PhotosDomainTests/NaturalSearchTests.swift.

#include "domain/CommandPalette.h"
#include "domain/FuzzyMatch.h"
#include "domain/NaturalSearch.h"
#include "domain/SearchDates.h"

#include <QCoreApplication>
#include <QTest>

using namespace ncp::domain;
using namespace Qt::StringLiterals;

namespace {

const QTimeZone berlin("Europe/Berlin");
const QLocale gb(QLocale::English, QLocale::UnitedKingdom);

SearchDates::Context context(const QLocale &locale = gb)
{
    // Wednesday, 25 November 2026, 10:00 in Berlin.
    SearchDates::Context c;
    c.calendar = CalendarContext{berlin, locale};
    c.now = QDateTime(QDate(2026, 11, 25), QTime(10, 0), berlin);
    return c;
}

QDateTime day(int y, int m, int d)
{
    return QDate(y, m, d).startOfDay(berlin);
}

SearchVocabulary vocabulary()
{
    SearchVocabulary v;
    v.places = {u"Lisbon"_s, u"New York"_s, u"São Paulo"_s};
    v.people = {u"Anna Schmidt"_s, u"Ben"_s, u"Jan"_s};
    v.tags = {{7, u"Holiday"_s}};
    v.albums = {{u"own:Summer"_s, u"Summer"_s}, {u"own:Road trip"_s, u"Road trip"_s}, {u"own:Lisbon 2025"_s, u"Lisbon 2025"_s}};
    v.labels = {u"dog"_s, u"beach"_s, u"snow"_s, u"sunset"_s};
    return v;
}

QList<SearchFilter> read(const QString &query)
{
    return NaturalSearch::interpret(query, vocabulary(), context()).filters;
}

std::pair<double, double> range(const QDateTime &a, const QDateTime &b)
{
    return {double(a.toSecsSinceEpoch()), double(b.toSecsSinceEpoch())};
}

std::optional<std::pair<double, double>> rangeOf(const SearchFilter &filter)
{
    if (filter.kind != SearchFilter::Kind::DateRange)
        return std::nullopt;
    return std::pair{filter.start, filter.end};
}

std::optional<SearchDates::Match> date(const QString &query, const SearchDates::Context &c = context())
{
    QStringList words;
    for (const auto &token : NaturalSearch::tokens(query))
        words.append(FuzzyMatch::fold(token));
    const auto match = SearchDates::match(words, 0, c);
    if (!match || match->length != words.size())
        return std::nullopt;
    return match;
}

CommandPalette::Item item(const QString &id, const QString &title, CommandPalette::Kind kind, bool needsSelection = false,
                          const QStringList &keywords = {})
{
    CommandPalette::Item i;
    i.id = id;
    i.title = title;
    i.kind = kind;
    i.keywords = keywords;
    i.needsSelection = needsSelection;
    return i;
}

QList<CommandPalette::Item> paletteItems()
{
    using K = CommandPalette::Kind;
    return {
        item(u"go:library"_s, u"Library"_s, K::Destination),
        item(u"go:settings"_s, u"Settings"_s, K::Destination, false, {u"preferences"_s}),
        item(u"go:backup"_s, u"Backup"_s, K::Destination, false, {u"settings"_s, u"upload"_s}),
        item(u"album:own:Summer"_s, u"Summer"_s, K::Album),
        item(u"album:own:Summer camp"_s, u"Summer camp"_s, K::Album),
        item(u"place:Lisbon"_s, u"Lisbon"_s, K::Place),
        item(u"person:Anna"_s, u"Anna"_s, K::Person),
        item(u"command:newAlbum"_s, u"New Album…"_s, K::Command),
        item(u"command:toggleFavorite"_s, u"Add to Favorites"_s, K::Command, true, {u"favourite"_s}),
        item(u"command:delete"_s, u"Delete…"_s, K::Command, true),
    };
}

QStringList idsOf(const QList<CommandPalette::Item> &items, int count)
{
    QStringList result;
    for (int i = 0; i < std::min<int>(count, int(items.size())); ++i)
        result.append(items[i].id);
    return result;
}

} // namespace

class TestNaturalSearch : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void theExampleSentenceBecomesFourChips()
    {
        const auto filters = read(u"videos of Anna at the beach last summer"_s);
        QCOMPARE(filters.size(), 4);
        QCOMPARE(filters[0], SearchFilter::videos());
        QCOMPARE(filters[1], SearchFilter::person(u"Anna Schmidt"_s));
        QCOMPARE(filters[2], SearchFilter::label(u"beach"_s));
        QCOMPARE(rangeOf(filters[3]), std::optional(range(day(2026, 6, 1), day(2026, 9, 1))));
        QCOMPARE(filters[3].label(), u"Summer 2026"_s);
    }

    void placesYearsFavouritesAndPeople()
    {
        const auto lisbon = read(u"Lisbon 2019"_s);
        QCOMPARE(lisbon.first(), SearchFilter::place(u"Lisbon"_s));
        QCOMPARE(rangeOf(lisbon.last()), std::optional(range(day(2019, 1, 1), day(2020, 1, 1))));
        QCOMPARE(read(u"favourites of Anna"_s), (QList{SearchFilter::favorites(), SearchFilter::person(u"Anna Schmidt"_s)}));
        QCOMPARE(read(u"photos in new york"_s), QList{SearchFilter::place(u"New York"_s)});
        // Diacritics and possessives do not matter.
        QCOMPARE(read(u"Anna's pictures from Sao Paulo"_s),
                 (QList{SearchFilter::person(u"Anna Schmidt"_s), SearchFilter::place(u"São Paulo"_s)}));
        // A tag, and an album only next to the word "album".
        QCOMPARE(read(u"holiday dogs"_s), (QList{SearchFilter::tag(7, u"Holiday"_s), SearchFilter::label(u"dog"_s)}));
        QCOMPARE(read(u"album road trip"_s), QList{SearchFilter::album(u"own:Road trip"_s, u"Road trip"_s)});
        QCOMPARE(read(u"summer album"_s), QList{SearchFilter::album(u"own:Summer"_s, u"Summer"_s)});
    }

    void anAlbumNamedLikeAPlaceDoesNotHideThePlace()
    {
        const auto filters = read(u"Lisbon 2025"_s);
        QCOMPARE(filters.first(), SearchFilter::place(u"Lisbon"_s));
        QCOMPARE(filters.last().label(), u"2025"_s);
        QCOMPARE(read(u"album lisbon 2025"_s), QList{SearchFilter::album(u"own:Lisbon 2025"_s, u"Lisbon 2025"_s)});
    }

    void aPersonAfterWithBeatsAMonth()
    {
        QCOMPARE(read(u"with jan"_s), QList{SearchFilter::person(u"Jan"_s)});
        QCOMPARE(rangeOf(read(u"jan 2020"_s).first()), std::optional(range(day(2020, 1, 1), day(2020, 2, 1))));
    }

    void ratingsAndMediaKinds()
    {
        QCOMPARE(read(u"5 stars"_s), QList{SearchFilter::rating(5)});
        QCOMPARE(read(u"4+ stars beach"_s), (QList{SearchFilter::rating(4), SearchFilter::label(u"beach"_s)}));
        QCOMPARE(read(u"★★★"_s), QList{SearchFilter::rating(3)});
        QCOMPARE(read(u"rated 2"_s), QList{SearchFilter::rating(2)});
        QCOMPARE(read(u"at least 3 stars"_s), QList{SearchFilter::rating(3)});
        QCOMPARE(read(u"three-star snow"_s), (QList{SearchFilter::rating(3), SearchFilter::label(u"snow"_s)}));
        QCOMPARE(read(u"5-stars"_s), QList{SearchFilter::rating(5)});
        QCOMPARE(read(u"4-stars beach"_s), (QList{SearchFilter::rating(4), SearchFilter::label(u"beach"_s)}));
        QCOMPARE(read(u"photos only"_s), QList{SearchFilter::photos()});
        QCOMPARE(read(u"no videos"_s), QList{SearchFilter::photos()});
        QCOMPARE(read(u"clips with Ben"_s), (QList{SearchFilter::videos(), SearchFilter::person(u"Ben"_s)}));
        // File types (desktop addition).
        QCOMPARE(read(u"heic from 2019"_s).first(), SearchFilter::fileType(u"heic"_s));
        QCOMPARE(read(u"jpg"_s), QList{SearchFilter::fileType(u"jpeg"_s)});
    }

    void wordsThatAreNotUnderstoodStayFreeText()
    {
        QCOMPARE(read(u"IMG_1234"_s), QList{SearchFilter::text(u"IMG_1234"_s)});
        QCOMPARE(read(u"Anna birthday cake"_s),
                 (QList{SearchFilter::person(u"Anna Schmidt"_s), SearchFilter::label(u"cake"_s), SearchFilter::text(u"birthday"_s)}));
        const auto plain = NaturalSearch::interpret(u"vacation"_s, vocabulary(), context());
        QVERIFY(!plain.isStructured());
        QCOMPARE(plain.text(), std::optional(u"vacation"_s));
    }

    void datesInManyForms_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QDateTime>("start");
        QTest::addColumn<QDateTime>("end");
        auto row = [](const char *text, QDateTime a, QDateTime b) { QTest::newRow(text) << QString::fromUtf8(text) << a << b; };
        row("2019", day(2019, 1, 1), day(2020, 1, 1));
        row("june 2023", day(2023, 6, 1), day(2023, 7, 1));
        row("jun 2023", day(2023, 6, 1), day(2023, 7, 1));
        row("june of 2023", day(2023, 6, 1), day(2023, 7, 1));
        // A month without a year: the last one that has begun.
        row("december", day(2025, 12, 1), day(2026, 1, 1));
        row("march", day(2026, 3, 1), day(2026, 4, 1));
        row("3 march 2021", day(2021, 3, 3), day(2021, 3, 4));
        row("3rd of march 2021", day(2021, 3, 3), day(2021, 3, 4));
        row("march 3rd 2021", day(2021, 3, 3), day(2021, 3, 4));
        row("2021-03-03", day(2021, 3, 3), day(2021, 3, 4));
        row("2021-03", day(2021, 3, 1), day(2021, 4, 1));
        row("summer 2019", day(2019, 6, 1), day(2019, 9, 1));
        row("winter 2019", day(2019, 12, 1), day(2020, 3, 1));
        row("last summer", day(2026, 6, 1), day(2026, 9, 1));
        // Autumn 2026 is not over yet: the last one that is.
        row("last autumn", day(2025, 9, 1), day(2025, 12, 1));
        row("this autumn", day(2026, 9, 1), day(2026, 12, 1));
        // A day without a year: the last time it came; 29 February in the last leap year.
        row("3 march", day(2026, 3, 3), day(2026, 3, 4));
        row("december 3", day(2025, 12, 3), day(2025, 12, 4));
        row("feb 29", day(2024, 2, 29), day(2024, 3, 1));
        row("29 february", day(2024, 2, 29), day(2024, 3, 1));
        row("christmas 2022", day(2022, 12, 24), day(2022, 12, 27));
        row("christmas", day(2025, 12, 24), day(2025, 12, 27));
        row("new year's eve 2020", day(2020, 12, 31), day(2021, 1, 1));
        // Easter 2019 was on 21 April: Good Friday to Easter Monday.
        row("easter 2019", day(2019, 4, 19), day(2019, 4, 23));
        row("halloween", day(2026, 10, 31), day(2026, 11, 1));
        row("90s", day(1990, 1, 1), day(2000, 1, 1));
        row("1980s", day(1980, 1, 1), day(1990, 1, 1));
        row("2018-2020", day(2018, 1, 1), day(2021, 1, 1));
        row("2018 to 2020", day(2018, 1, 1), day(2021, 1, 1));
        row("from 2020 to 2018", day(2018, 1, 1), day(2021, 1, 1));
        row("between june 2020 and march 2021", day(2020, 6, 1), day(2021, 4, 1));
        row("today", day(2026, 11, 25), day(2026, 11, 26));
        row("yesterday", day(2026, 11, 24), day(2026, 11, 25));
        row("last month", day(2026, 10, 1), day(2026, 11, 1));
        row("this year", day(2026, 1, 1), day(2027, 1, 1));
        row("last year", day(2025, 1, 1), day(2026, 1, 1));
        row("last june", day(2026, 6, 1), day(2026, 7, 1));
        row("3 years ago", day(2023, 1, 1), day(2024, 1, 1));
        row("two months ago", day(2026, 9, 1), day(2026, 10, 1));
        row("last 10 days", day(2026, 11, 16), day(2026, 11, 26));
        row("recently", day(2026, 10, 26), day(2026, 11, 26));
    }

    void datesInManyForms()
    {
        QFETCH(QString, text);
        QFETCH(QDateTime, start);
        QFETCH(QDateTime, end);
        const auto found = date(text);
        QVERIFY2(found.has_value(), qPrintable(text));
        QCOMPARE(found->start, start);
        QCOMPARE(found->end, end);
    }

    void dateLabelsAndNonDates()
    {
        QCOMPARE(date(u"summer 2019"_s)->label, u"Summer 2019"_s);
        QCOMPARE(date(u"christmas 2022"_s)->label, u"Christmas 2022"_s);
        QCOMPARE(date(u"june 2023"_s)->label, u"June 2023"_s);
        QVERIFY(!date(u"1234"_s));
        QVERIFY(!date(u"2031"_s));
        QVERIFY(!date(u"2021-13-01"_s));
        QVERIFY(!date(u"31 february 2021"_s));
    }

    void leapDayBeforeItCameThisLeapYear()
    {
        // 10 February 2028: 29 February 2028 has not come yet, 2024's is the last one.
        auto c = context();
        c.now = QDateTime(QDate(2028, 2, 10), QTime(10, 0), berlin);
        const auto found = date(u"29 february"_s, c);
        QVERIFY(found);
        QCOMPARE(found->start, day(2024, 2, 29));
        c.now = QDateTime(QDate(2028, 3, 1), QTime(10, 0), berlin);
        QCOMPARE(date(u"feb 29"_s, c)->start, day(2028, 2, 29));
    }

    void weeksAndWeekends()
    {
        // Wednesday 25 November 2026; weeks start on Monday in en_GB.
        const auto lastWeek = date(u"last week"_s);
        QVERIFY(lastWeek);
        QCOMPARE(lastWeek->start, day(2026, 11, 16));
        QCOMPARE(lastWeek->end, day(2026, 11, 23));
        const auto weekend = date(u"last weekend"_s);
        QVERIFY(weekend);
        // The last weekend that is over: Saturday 21 and Sunday 22 November.
        QCOMPARE(weekend->start, day(2026, 11, 21));
        QCOMPARE(weekend->end, day(2026, 11, 23));
    }

    void seasonsAreTheOtherWayRoundInTheSouth()
    {
        const auto sydney = context(QLocale(QLocale::English, QLocale::Australia));
        const auto match = SearchDates::match({u"summer"_s, u"2019"_s}, 0, sydney);
        QVERIFY(match);
        QCOMPARE(match->start, day(2019, 12, 1));
        QCOMPARE(match->end, day(2020, 3, 1));
    }

    void monthNamesOfTheUsersLanguageToo()
    {
        const auto german = context(QLocale(QLocale::German, QLocale::Germany));
        const auto match = SearchDates::match({FuzzyMatch::fold(u"märz"_s), u"2021"_s}, 0, german);
        QVERIFY(match);
        QCOMPARE(match->start, day(2021, 3, 1));
        QCOMPARE(match->end, day(2021, 4, 1));
        const auto english = SearchDates::match({u"march"_s, u"2021"_s}, 0, german);
        QVERIFY(english);
        QCOMPARE(english->start, match->start);
    }

    void dateChipsMoveByTheirOwnKindOfPeriod()
    {
        const auto c = context();
        const auto year = SearchDates::shifted(day(2019, 1, 1), day(2020, 1, 1), u"2019"_s, -1, c);
        QVERIFY(year);
        QCOMPARE(rangeOf(*year), std::optional(range(day(2018, 1, 1), day(2019, 1, 1))));
        QCOMPARE(year->label(), u"2018"_s);
        const auto month = SearchDates::shifted(day(2023, 12, 1), day(2024, 1, 1), u"December 2023"_s, 1, c);
        QCOMPARE(rangeOf(*month), std::optional(range(day(2024, 1, 1), day(2024, 2, 1))));
        QCOMPARE(month->label(), u"January 2024"_s);
        const auto summer = SearchDates::shifted(day(2019, 6, 1), day(2019, 9, 1), u"Summer 2019"_s, -1, c);
        QCOMPARE(rangeOf(*summer), std::optional(range(day(2018, 6, 1), day(2018, 9, 1))));
        QCOMPARE(summer->label(), u"Summer 2018"_s);
        const auto week = SearchDates::shifted(day(2026, 11, 16), day(2026, 11, 23), u"Last week"_s, -1, c);
        QCOMPARE(rangeOf(*week), std::optional(range(day(2026, 11, 9), day(2026, 11, 16))));
    }

    void suggestionsForTypedText()
    {
        const auto march = SearchSuggestions::dateFilters(u"march 2024"_s, context());
        QCOMPARE(march.size(), 1);
        QCOMPARE(march.first().label(), u"March 2024"_s);
        const auto june = SearchSuggestions::dateFilters(u"jun"_s, context());
        QCOMPARE(june.size(), 3);
        QCOMPARE(rangeOf(june.first()), std::optional(range(day(2026, 6, 1), day(2026, 7, 1))));
        QCOMPARE(SearchSuggestions::dateFilters(u"2019"_s, context()).first().label(), u"2019"_s);
        const auto lis = SearchSuggestions::suggestions(u"lis"_s, vocabulary(), context());
        QVERIFY(lis.contains(SearchFilter::place(u"Lisbon"_s)));
        QCOMPARE(lis.last(), SearchFilter::text(u"lis"_s));
        const auto fav = SearchSuggestions::suggestions(u"fav"_s, vocabulary(), context());
        QVERIFY(fav.contains(SearchFilter::favorites()));
        QVERIFY(SearchSuggestions::suggestions(u"vid"_s, vocabulary(), context()).contains(SearchFilter::videos()));
        QVERIFY(SearchSuggestions::suggestions(u"hei"_s, vocabulary(), context()).contains(SearchFilter::fileType(u"heic"_s)));
        // Prefix matches first.
        QCOMPARE(SearchSuggestions::matches({u"Alisbon"_s, u"Lisbon"_s}, u"lis"_s), (QStringList{u"Lisbon"_s, u"Alisbon"_s}));
    }

    void filtersRoundTripThroughJson()
    {
        const QList<SearchFilter> filters{SearchFilter::place(u"Lisbon"_s), SearchFilter::tag(7, u"Holiday"_s),
                                          SearchFilter::dateRange(10, 20, u"2019"_s), SearchFilter::favorites(),
                                          SearchFilter::fileType(u"raw"_s)};
        QCOMPARE(SearchFilter::listFromJson(SearchFilter::toJson(filters)), filters);
        QCOMPARE(SearchFilter::fromJson(QJsonObject{{u"kind"_s, u"bogus"_s}}), std::nullopt);
    }
};

/// Forgiving matching for the command palette.
class TestFuzzyMatch : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void prefixesTyposAndAbbreviationsMatch()
    {
        const auto exact = FuzzyMatch::score(u"lisbon"_s, u"Lisbon"_s);
        const auto prefix = FuzzyMatch::score(u"lis"_s, u"Lisbon"_s);
        const auto typo = FuzzyMatch::score(u"lisbn"_s, u"Lisbon"_s);
        const auto swapped = FuzzyMatch::score(u"lsibon"_s, u"Lisbon"_s);
        const auto abbreviation = FuzzyMatch::score(u"lsbn"_s, u"Lisbon"_s);
        QVERIFY(exact && prefix && typo && swapped && abbreviation);
        QVERIFY(*exact > *prefix);
        QVERIFY(*prefix > *typo);
        QVERIFY(*typo >= *abbreviation);
        QVERIFY(*swapped > 0);
        QVERIFY(!FuzzyMatch::score(u"paris"_s, u"Lisbon"_s));
        QVERIFY(FuzzyMatch::score(u"SAO"_s, u"São Paulo"_s));
        QVERIFY(FuzzyMatch::score(u"new alb"_s, u"New Album…"_s));
        QVERIFY(FuzzyMatch::score(u"newal"_s, u"New Album…"_s));
        QVERIFY(!FuzzyMatch::score(u"new zebra"_s, u"New Album…"_s));
        const auto keyword = FuzzyMatch::score(u"trash"_s, u"Recently deleted"_s, {u"trash"_s});
        QVERIFY(keyword && *keyword < *exact);
    }

    void wordsInTheNamesOrderRankHigher()
    {
        QVERIFY(*FuzzyMatch::score(u"summer 2019"_s, u"Summer 2019"_s) > *FuzzyMatch::score(u"2019 summer"_s, u"Summer 2019"_s));
        QVERIFY(*FuzzyMatch::score(u"lisbon"_s, u"Lisbon"_s) > *FuzzyMatch::score(u"lisbon"_s, u"Lisbon airport"_s));
    }
};

/// The command palette's entries and their order.
class TestCommandPalette : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void theBestMatchComesFirst()
    {
        auto items = paletteItems();
        items.append(item(u"album:own:Lisbon 2025"_s, u"Lisbon 2025"_s, CommandPalette::Kind::Album));
        QCOMPARE(idsOf(CommandPalette::rank(u"lisbn"_s, items, {}, false), 2),
                 (QStringList{u"place:Lisbon"_s, u"album:own:Lisbon 2025"_s}));
        QCOMPARE(CommandPalette::rank(u"new album"_s, paletteItems(), {}, false).first().id, u"command:newAlbum"_s);
        QCOMPARE(CommandPalette::rank(u"settings backup"_s, paletteItems(), {}, false).first().id, u"go:backup"_s);
        QCOMPARE(idsOf(CommandPalette::rank(u"summer"_s, paletteItems(), {}, false), 2),
                 (QStringList{u"album:own:Summer"_s, u"album:own:Summer camp"_s}));
    }

    void selectionCommandsOnlyWithASelection()
    {
        const auto without = CommandPalette::rank(u"fav"_s, paletteItems(), {}, false);
        QVERIFY(std::none_of(without.begin(), without.end(), [](const auto &i) { return i.id == u"command:toggleFavorite"; }));
        QCOMPARE(CommandPalette::rank(u"fav"_s, paletteItems(), {}, true).first().id, u"command:toggleFavorite"_s);
        const auto start = CommandPalette::rank(QString(), paletteItems(), {}, true);
        QCOMPARE(start.first().kind, CommandPalette::Kind::Command);
        QVERIFY(std::any_of(start.begin(), start.end(), [](const auto &i) { return i.id == u"go:library"; }));
    }

    void recentEntriesComeFirstAndRankHigher()
    {
        QCOMPARE(CommandPalette::rank(QString(), paletteItems(), {u"person:Anna"_s, u"gone"_s}, false).first().id, u"person:Anna"_s);
        QCOMPARE(CommandPalette::rank(u"summer"_s, paletteItems(), {u"album:own:Summer camp"_s}, false).first().id,
                 u"album:own:Summer camp"_s);
        QCOMPARE(CommandPalette::remembering(u"a"_s, {u"b"_s, u"a"_s, u"c"_s}), (QStringList{u"a"_s, u"b"_s, u"c"_s}));
        QStringList many;
        for (int i = 0; i < 20; ++i)
            many.append(QString::number(i));
        QCOMPARE(CommandPalette::remembering(u"x"_s, many).size(), CommandPalette::recentLimit);
    }

    void wordsThatSaySeveralThingsBecomeOneSearchOnTop()
    {
        const auto year = SearchFilter::dateRange(0, 1, u"2019"_s);
        const NaturalSearch::Interpretation interpretation{{SearchFilter::place(u"Lisbon"_s), year}};
        const auto ranked = CommandPalette::rank(u"Lisbon 2019"_s, paletteItems(), {}, false, interpretation);
        QCOMPARE(ranked.first().kind, CommandPalette::Kind::Search);
        QCOMPARE(ranked.first().title, u"Lisbon · 2019"_s);
        QCOMPARE(SearchFilter::listFromJson(ranked.first().action[u"filters"].toArray()),
                 (QList{SearchFilter::place(u"Lisbon"_s), year}));
        const auto single = CommandPalette::rank(u"Lisbon"_s, paletteItems(), {}, false,
                                                 NaturalSearch::Interpretation{{SearchFilter::place(u"Lisbon"_s)}});
        QCOMPARE(single.first().id, u"place:Lisbon"_s);
    }

    void aNameTypedInFullStaysAboveTheSearch()
    {
        auto items = paletteItems();
        items.append(item(u"album:own:Lisbon 2025"_s, u"Lisbon 2025"_s, CommandPalette::Kind::Album));
        const auto year = SearchFilter::dateRange(0, 1, u"2025"_s);
        const auto ranked = CommandPalette::rank(u"Lisbon 2025"_s, items, {}, false,
                                                 NaturalSearch::Interpretation{{SearchFilter::place(u"Lisbon"_s), year}});
        QCOMPARE(ranked[0].kind, CommandPalette::Kind::Album);
        QCOMPARE(ranked[1].kind, CommandPalette::Kind::Search);
    }

    void intents()
    {
        using T = CommandPalette::Intent::Type;
        QCOMPARE(CommandPalette::intent(u"add to Summer"_s), std::optional(CommandPalette::Intent{T::AddToAlbum, u"summer"_s, 0}));
        QCOMPARE(CommandPalette::intent(u"add to album Road trip"_s),
                 std::optional(CommandPalette::Intent{T::AddToAlbum, u"road trip"_s, 0}));
        QCOMPARE(CommandPalette::intent(u"put in summer"_s), std::optional(CommandPalette::Intent{T::AddToAlbum, u"summer"_s, 0}));
        QCOMPARE(CommandPalette::intent(u"rate 4"_s), std::optional(CommandPalette::Intent{T::Rate, {}, 4}));
        QCOMPARE(CommandPalette::intent(u"3 stars"_s), std::optional(CommandPalette::Intent{T::Rate, {}, 3}));
        QCOMPARE(CommandPalette::intent(u"★★"_s), std::optional(CommandPalette::Intent{T::Rate, {}, 2}));
        QCOMPARE(CommandPalette::intent(u"new album"_s), std::nullopt);
        QCOMPARE(CommandPalette::intent(u"add to"_s), std::nullopt);
    }
};

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    int status = 0;
    {
        TestNaturalSearch test;
        status |= QTest::qExec(&test, argc, argv);
    }
    {
        TestFuzzyMatch test;
        status |= QTest::qExec(&test, argc, argv);
    }
    {
        TestCommandPalette test;
        status |= QTest::qExec(&test, argc, argv);
    }
    return status;
}

#include "test_search.moc"
