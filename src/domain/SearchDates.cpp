// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosDomain/SearchDates.swift.

#include "SearchDates.h"

#include "FuzzyMatch.h"

#include <QCoreApplication>
#include <QHash>
#include <QRegularExpression>
#include <QSet>

#include <functional>

using namespace Qt::StringLiterals;

namespace ncp::domain::SearchDates {

namespace {

using Words = QStringList;
using Parser = std::function<std::optional<Match>(const Words &, const Context &)>;

enum class Unit { Day, Week, Month, Year };

QDateTime add(const QDateTime &value, Unit unit, int amount)
{
    switch (unit) {
    case Unit::Day: return value.addDays(amount);
    case Unit::Week: return value.addDays(7 * qint64(amount));
    case Unit::Month: return value.addMonths(amount);
    case Unit::Year: return value.addYears(amount);
    }
    return value;
}

std::optional<Match> make(const std::optional<QDateTime> &start, const QDateTime &end, const QString &label, int length)
{
    if (!start || !start->isValid() || !end.isValid() || end <= *start)
        return std::nullopt;
    return Match{*start, end, label, length};
}

std::optional<std::pair<QDateTime, QDateTime>> range(const std::optional<QDateTime> &start, Unit unit, int amount)
{
    if (!start)
        return std::nullopt;
    const QDateTime end = add(*start, unit, amount);
    if (end <= *start)
        return std::nullopt;
    return std::pair{*start, end};
}

/// The interval of the day, week, month or year that holds `value`.
std::pair<QDateTime, QDateTime> interval(Unit unit, const QDateTime &value, const Context &context)
{
    const QDate day = context.calendar.inZone(value).date();
    const QTimeZone &zone = context.calendar.zone;
    QDate first = day;
    switch (unit) {
    case Unit::Day: break;
    case Unit::Week: {
        const int firstDay = int(context.calendar.locale.firstDayOfWeek());
        first = day.addDays(-((day.dayOfWeek() - firstDay + 7) % 7));
        break;
    }
    case Unit::Month: first = QDate(day.year(), day.month(), 1); break;
    case Unit::Year: first = QDate(day.year(), 1, 1); break;
    }
    const QDateTime start = first.startOfDay(zone);
    return {start, add(start, unit, 1)};
}

std::optional<Unit> unit(const QString &word)
{
    if (word == u"day" || word == u"days")
        return Unit::Day;
    if (word == u"week" || word == u"weeks")
        return Unit::Week;
    if (word == u"month" || word == u"months")
        return Unit::Month;
    if (word == u"year" || word == u"years")
        return Unit::Year;
    return std::nullopt;
}

/// A day of a month in digits: "3", "3rd", "3.".
std::optional<int> dayNumber(const QString &word)
{
    if (word.isEmpty() || !word.front().isDigit() || word.size() > 4)
        return std::nullopt;
    const auto value = number(word);
    if (!value || *value < 1 || *value > 31)
        return std::nullopt;
    return value;
}

/// A year a photo can have been taken in: four digits, 1900 up to next year.
std::optional<int> year(const QString &word, const Context &context)
{
    bool ok = false;
    const int value = word.toInt(&ok);
    if (word.size() != 4 || !ok || value < 1900 || value > context.currentYear() + 1)
        return std::nullopt;
    return value;
}

std::optional<QDateTime> date(int y, int m, int d, const Context &context)
{
    return context.calendar.date(y, m, d);
}

QString monthLabel(const QDateTime &start, const Context &context)
{
    return DateText::monthLabel(start, context.calendar);
}

QString dayLabel(const QDateTime &start, const Context &context)
{
    return DateText::dayLabel(start, context.calendar);
}

std::optional<Match> combined(const QDateTime &start, const QDateTime &end, int length, const Context &context)
{
    if (end <= start)
        return std::nullopt;
    return Match{start, end, DateRangeLabel::forRange(start, end, context.calendar), length};
}

// MARK: Parsers (each reads the start of the words)

/// "2019".
std::optional<Match> yearParser(const Words &words, const Context &context)
{
    if (words.isEmpty())
        return std::nullopt;
    const auto value = year(words.first(), context);
    if (!value)
        return std::nullopt;
    const auto r = yearRange(*value, context);
    if (!r)
        return std::nullopt;
    return Match{r->first, r->second, QString::number(*value), 1};
}

std::optional<Match> span(int from, int to, int length, const Context &context)
{
    const int low = std::min(from, to), high = std::max(from, to);
    const auto first = yearRange(low, context);
    const auto last = yearRange(high, context);
    if (!first || !last)
        return std::nullopt;
    return Match{first->first, last->second, QString::number(low) + u'–' + QString::number(high), length};
}

/// "2018-2020", "2018–2020", "2018 to 2020", "from 2018 to 2020", "2018 until 2020", "since 2020".
std::optional<Match> yearSpan(const Words &words, const Context &context)
{
    int offset = 0;
    if (!words.isEmpty() && (words.first() == u"from" || words.first() == u"since"))
        offset = 1;
    if (words.size() <= offset)
        return std::nullopt;
    const QString &word = words[offset];
    for (const QString &separator : {u"-"_s, u"–"_s, u"—"_s}) {
        if (!word.contains(separator))
            continue;
        const auto parts = word.split(separator);
        if (parts.size() == 2) {
            const auto from = year(parts[0], context);
            const auto to = year(parts[1], context);
            if (from && to)
                return span(*from, *to, offset + 1, context);
        }
    }
    const auto from = year(word, context);
    if (!from)
        return std::nullopt;
    static const QSet<QString> joins{u"to"_s, u"until"_s, u"till"_s, u"through"_s, u"-"_s, u"–"_s};
    if (words.size() > offset + 2 && joins.contains(words[offset + 1])) {
        if (const auto to = year(words[offset + 2], context))
            return span(*from, *to, offset + 3, context);
    }
    if (words.first() == u"since") {
        const auto r = yearRange(*from, context);
        const QDateTime end = context.calendar.startOfDay(context.now).addDays(1);
        if (r && end > r->first)
            return Match{r->first, end, QCoreApplication::translate("SearchDates", "Since %1").arg(*from), 2};
    }
    return std::nullopt;
}

/// "90s", "1990s", "'90s".
std::optional<Match> decade(const Words &words, const Context &context)
{
    if (words.isEmpty() || !words.first().endsWith(u's'))
        return std::nullopt;
    QString word = words.first().chopped(1);
    word.remove(u'\'').remove(QChar(0x2019));
    bool ok = false;
    const int value = word.toInt(&ok);
    if (!ok || value % 10 != 0 || word.startsWith(u'-') || word.startsWith(u'+'))
        return std::nullopt;
    int first = 0;
    if (word.size() == 2)
        first = value >= 30 ? 1900 + value : 2000 + value;
    else if (word.size() == 4)
        first = value;
    else
        return std::nullopt;
    if (first < 1900 || first > context.currentYear())
        return std::nullopt;
    const auto r = yearRange(first, context);
    if (!r)
        return std::nullopt;
    return make(r->first, r->first.addYears(10), QString::number(first) + u's', 1);
}

/// "2021-03-03", "2021-03".
std::optional<Match> isoDate(const Words &words, const Context &context)
{
    if (words.isEmpty())
        return std::nullopt;
    const auto parts = words.first().split(u'-');
    if (parts.size() < 2)
        return std::nullopt;
    const auto y = year(parts[0], context);
    bool ok = false;
    const int m = parts[1].toInt(&ok);
    if (!y || !ok || m < 1 || m > 12)
        return std::nullopt;
    if (parts.size() == 2) {
        const auto r = range(date(*y, m, 1, context), Unit::Month, 1);
        if (!r)
            return std::nullopt;
        return Match{r->first, r->second, monthLabel(r->first, context), 1};
    }
    const int d = parts[2].toInt(&ok);
    if (parts.size() != 3 || !ok || d < 1 || d > 31)
        return std::nullopt;
    const auto r = range(date(*y, m, d, context), Unit::Day, 1);
    if (!r)
        return std::nullopt;
    return Match{r->first, r->second, dayLabel(r->first, context), 1};
}

/// The year of the last `month` that has begun.
int lastStarted(int month, const Context &context)
{
    return month <= context.calendar.month(context.now) ? context.currentYear() : context.currentYear() - 1;
}

/// "june 2023", "jun", "june of 2023" (a month without a year is the last one that has begun).
std::optional<Match> monthYear(const Words &words, const Context &context)
{
    if (words.isEmpty())
        return std::nullopt;
    const auto m = month(words.first(), context.calendar.locale);
    if (!m)
        return std::nullopt;
    int length = 1;
    std::optional<int> y;
    if (words.size() > 1 && (y = year(words[1], context))) {
        length = 2;
    } else if (words.size() > 2 && words[1] == u"of" && (y = year(words[2], context))) {
        length = 3;
    }
    const int resolved = y.value_or(lastStarted(*m, context));
    const auto r = range(date(resolved, *m, 1, context), Unit::Month, 1);
    if (!r)
        return std::nullopt;
    return Match{r->first, r->second, monthLabel(r->first, context), length};
}

std::optional<Match> day(int d, int m, const Words &words, int yearAt, const Context &context)
{
    int y = 0;
    int length = yearAt;
    if (words.size() > yearAt && year(words[yearAt], context)) {
        y = *year(words[yearAt], context);
        ++length;
    } else {
        // Without a year: the last time that day came (29 February: the last leap year).
        y = context.currentYear();
        for (int back = 0; back <= 8; ++back, --y) {
            if (const auto candidate = date(y, m, d, context); candidate && *candidate <= context.now)
                break;
        }
    }
    const auto r = range(date(y, m, d, context), Unit::Day, 1);
    if (!r)
        return std::nullopt;
    return Match{r->first, r->second, dayLabel(r->first, context), length};
}

/// "3 march 2021", "3rd of march", "3. märz 2021".
std::optional<Match> dayMonthYear(const Words &words, const Context &context)
{
    if (words.size() < 2)
        return std::nullopt;
    const auto d = dayNumber(words[0]);
    if (!d)
        return std::nullopt;
    int index = 1;
    if (words[index] == u"of" && words.size() > 2)
        ++index;
    const auto m = month(words[index], context.calendar.locale);
    if (!m)
        return std::nullopt;
    return day(*d, *m, words, index + 1, context);
}

/// "march 3 2021", "march 3rd".
std::optional<Match> monthDayYear(const Words &words, const Context &context)
{
    if (words.size() < 2)
        return std::nullopt;
    const auto m = month(words[0], context.calendar.locale);
    const auto d = dayNumber(words[1]);
    if (!m || !d)
        return std::nullopt;
    return day(*d, *m, words, 2, context);
}

// MARK: Seasons

enum class Season { Spring, Summer, Autumn, Winter };

std::optional<Season> season(const QString &word)
{
    if (word == u"spring" || word == u"springtime")
        return Season::Spring;
    if (word == u"summer" || word == u"summertime")
        return Season::Summer;
    if (word == u"autumn" || word == u"fall")
        return Season::Autumn;
    if (word == u"winter" || word == u"wintertime")
        return Season::Winter;
    return std::nullopt;
}

/// Summer 2019; winter 2019 is December 2019 to February 2020 (in the south, summer 2019 is December to February).
std::optional<std::pair<QDateTime, QDateTime>> seasonRange(Season s, int y, const Context &context)
{
    int startMonth = 3;
    switch (s) {
    case Season::Spring: startMonth = 3; break;
    case Season::Summer: startMonth = 6; break;
    case Season::Autumn: startMonth = 9; break;
    case Season::Winter: startMonth = 12; break;
    }
    if (context.isSouthern())
        startMonth = (startMonth + 6 - 1) % 12 + 1;
    return range(date(y, startMonth, 1, context), Unit::Month, 3);
}

QString seasonLabel(Season s, int y)
{
    const QString number = QString::number(y);
    switch (s) {
    case Season::Spring: return QCoreApplication::translate("SearchDates", "Spring %1", "A search for photos of a season, e.g. Spring 2019.").arg(number);
    case Season::Summer: return QCoreApplication::translate("SearchDates", "Summer %1", "A search for photos of a season, e.g. Summer 2019.").arg(number);
    case Season::Autumn: return QCoreApplication::translate("SearchDates", "Autumn %1", "A search for photos of a season, e.g. Autumn 2019.").arg(number);
    case Season::Winter: return QCoreApplication::translate("SearchDates", "Winter %1", "A search for photos of a season, e.g. Winter 2019/20.").arg(number);
    }
    return number;
}

/// "summer 2019", "summer of 2019", "last summer", "this summer", "summer" (the last one that has begun).
std::optional<Match> seasonParser(const Words &words, const Context &context)
{
    int index = 0;
    QString which;
    static const QSet<QString> qualifiers{u"last"_s, u"this"_s, u"past"_s, u"previous"_s};
    if (!words.isEmpty() && qualifiers.contains(words.first())) {
        which = words.first();
        index = 1;
    }
    if (words.size() <= index)
        return std::nullopt;
    const auto s = season(words[index]);
    if (!s)
        return std::nullopt;
    int length = index + 1;
    std::optional<int> named;
    if (which.isEmpty()) {
        if (words.size() > index + 1 && year(words[index + 1], context)) {
            named = year(words[index + 1], context);
            length += 1;
        } else if (words.size() > index + 2 && words[index + 1] == u"of" && year(words[index + 2], context)) {
            named = year(words[index + 2], context);
            length += 2;
        }
    }
    int y = 0;
    if (named) {
        y = *named;
    } else {
        // The occurrences around now, newest first: this year's, last year's, the one before.
        const int years[] = {context.currentYear(), context.currentYear() - 1, context.currentYear() - 2};
        std::optional<int> found;
        for (int candidate : years) {
            const auto r = seasonRange(*s, candidate, context);
            if (!r)
                continue;
            const bool mustBeOver = which == u"last" || which == u"past" || which == u"previous";
            if (mustBeOver ? r->second <= context.now : r->first <= context.now) {
                found = candidate;
                break;
            }
        }
        if (!found)
            return std::nullopt;
        y = *found;
    }
    const auto r = seasonRange(*s, y, context);
    if (!r)
        return std::nullopt;
    return Match{r->first, r->second, seasonLabel(*s, y), length};
}

// MARK: Holidays

/// Western Easter Sunday (Anonymous Gregorian algorithm).
std::pair<int, int> easter(int y)
{
    const int a = y % 19, b = y / 100, c = y % 100, d = b / 4, e = b % 4, f = (b + 8) / 25, g = (b - f + 1) / 3;
    const int h = (19 * a + b - d - g + 15) % 30, i = c / 4, k = c % 4, l = (32 + 2 * e + 2 * i - h - k) % 7;
    const int m = (a + 11 * h + 22 * l) / 451;
    return {(h + l - 7 * m + 114) / 31, (h + l - 7 * m + 114) % 31 + 1};
}

enum class Holiday { ChristmasEve, Christmas, NewYearsEve, NewYearsDay, Halloween, Valentines, Easter };

std::optional<std::pair<QDateTime, QDateTime>> holidayRange(Holiday holiday, int y, const Context &context)
{
    int month = 12, dayOfMonth = 24, count = 1;
    switch (holiday) {
    case Holiday::ChristmasEve: month = 12; dayOfMonth = 24; break;
    // Christmas Eve to Boxing Day: the photos of Christmas.
    case Holiday::Christmas: month = 12; dayOfMonth = 24; count = 3; break;
    case Holiday::NewYearsEve: month = 12; dayOfMonth = 31; break;
    case Holiday::NewYearsDay: month = 1; dayOfMonth = 1; break;
    case Holiday::Halloween: month = 10; dayOfMonth = 31; break;
    case Holiday::Valentines: month = 2; dayOfMonth = 14; break;
    case Holiday::Easter: {
        const auto [m, d] = easter(y);
        month = m;
        dayOfMonth = d;
        break;
    }
    }
    auto start = date(y, month, dayOfMonth, context);
    if (!start)
        return std::nullopt;
    if (holiday == Holiday::Easter) {
        // Good Friday to Easter Monday.
        start = start->addDays(-2);
        count = 4;
    }
    return range(start, Unit::Day, count);
}

QString holidayLabel(Holiday holiday)
{
    switch (holiday) {
    case Holiday::ChristmasEve: return QCoreApplication::translate("SearchDates", "Christmas Eve", "A search for the photos of a holiday.");
    case Holiday::Christmas: return QCoreApplication::translate("SearchDates", "Christmas", "A search for the photos of a holiday.");
    case Holiday::NewYearsEve: return QCoreApplication::translate("SearchDates", "New Year’s Eve", "A search for the photos of a holiday.");
    case Holiday::NewYearsDay: return QCoreApplication::translate("SearchDates", "New Year’s Day", "A search for the photos of a holiday.");
    case Holiday::Halloween: return QCoreApplication::translate("SearchDates", "Halloween", "A search for the photos of a holiday.");
    case Holiday::Valentines: return QCoreApplication::translate("SearchDates", "Valentine’s Day", "A search for the photos of a holiday.");
    case Holiday::Easter: return QCoreApplication::translate("SearchDates", "Easter", "A search for the photos of a holiday.");
    }
    return {};
}

/// The words that name a holiday, and how many words they are.
std::optional<std::pair<Holiday, int>> namedHoliday(const Words &words, int from)
{
    struct Phrase
    {
        QStringList words;
        Holiday holiday;
    };
    static const QList<Phrase> phrases{
        {{u"christmas"_s, u"eve"_s}, Holiday::ChristmasEve},
        {{u"xmas"_s, u"eve"_s}, Holiday::ChristmasEve},
        {{u"new"_s, u"year's"_s, u"eve"_s}, Holiday::NewYearsEve},
        {{u"new"_s, u"years"_s, u"eve"_s}, Holiday::NewYearsEve},
        {{u"new"_s, u"year"_s, u"eve"_s}, Holiday::NewYearsEve},
        {{u"new"_s, u"year's"_s, u"day"_s}, Holiday::NewYearsDay},
        {{u"new"_s, u"years"_s, u"day"_s}, Holiday::NewYearsDay},
        {{u"valentine's"_s, u"day"_s}, Holiday::Valentines},
        {{u"valentines"_s, u"day"_s}, Holiday::Valentines},
        {{u"christmas"_s}, Holiday::Christmas},
        {{u"xmas"_s}, Holiday::Christmas},
        {{u"nye"_s}, Holiday::NewYearsEve},
        {{u"silvester"_s}, Holiday::NewYearsEve},
        {{u"halloween"_s}, Holiday::Halloween},
        {{u"valentine's"_s}, Holiday::Valentines},
        {{u"valentines"_s}, Holiday::Valentines},
        {{u"easter"_s}, Holiday::Easter},
        {{u"weihnachten"_s}, Holiday::Christmas},
        {{u"ostern"_s}, Holiday::Easter},
    };
    for (const auto &phrase : phrases) {
        if (words.size() - from < phrase.words.size())
            continue;
        bool same = true;
        for (int i = 0; i < phrase.words.size() && same; ++i)
            same = words[from + i] == phrase.words[i];
        if (same)
            return std::pair{phrase.holiday, int(phrase.words.size())};
    }
    return std::nullopt;
}

/// "christmas 2022", "christmas", "easter 2019", "new year's eve".
std::optional<Match> holiday(const Words &words, const Context &context)
{
    int index = 0;
    QString which;
    if (!words.isEmpty() && (words.first() == u"last" || words.first() == u"this")) {
        which = words.first();
        index = 1;
    }
    if (words.size() <= index)
        return std::nullopt;
    const auto named = namedHoliday(words, index);
    if (!named)
        return std::nullopt;
    const auto [h, count] = *named;
    int length = index + count;
    std::optional<int> y;
    if (which.isEmpty() && words.size() > length && year(words[length], context)) {
        y = year(words[length], context);
        ++length;
    }
    int resolved = 0;
    if (y) {
        resolved = *y;
    } else {
        // The last one that has begun ("last": that is over).
        const bool mustBeOver = which == u"last";
        std::optional<int> found;
        for (int candidate : {context.currentYear(), context.currentYear() - 1}) {
            const auto r = holidayRange(h, candidate, context);
            if (r && (mustBeOver ? r->second <= context.now : r->first <= context.now)) {
                found = candidate;
                break;
            }
        }
        if (!found)
            return std::nullopt;
        resolved = *found;
    }
    const auto r = holidayRange(h, resolved, context);
    if (!r)
        return std::nullopt;
    return Match{r->first, r->second, holidayLabel(h) + u' ' + QString::number(resolved), length};
}

// MARK: Relative

std::optional<std::pair<QDate, QDate>> weekendAround(const QDate &day, const QLocale &locale)
{
    const auto working = locale.weekdays();
    auto isWeekend = [&](const QDate &d) { return !working.contains(Qt::DayOfWeek(d.dayOfWeek())); };
    if (!isWeekend(day))
        return std::nullopt;
    QDate first = day, last = day;
    for (int i = 0; i < 7 && isWeekend(first.addDays(-1)); ++i)
        first = first.addDays(-1);
    for (int i = 0; i < 7 && isWeekend(last.addDays(1)); ++i)
        last = last.addDays(1);
    return std::pair{first, last.addDays(1)};
}

/// The last weekend that began before `day` (not the one `day` is in).
std::optional<std::pair<QDate, QDate>> weekendBefore(const QDate &day, const QLocale &locale)
{
    for (int i = 1; i <= 14; ++i) {
        const QDate candidate = day.addDays(-i);
        if (const auto weekend = weekendAround(candidate, locale); weekend && weekend->first < day && weekend->second <= day)
            return weekend;
    }
    return std::nullopt;
}

/// "this weekend": the one on now, else the last one; "last weekend": the last one that is over.
std::optional<Match> weekend(bool last, const Context &context)
{
    const QDate today = context.calendar.inZone(context.now).date();
    const QLocale &locale = context.calendar.locale;
    std::optional<std::pair<QDate, QDate>> chosen;
    if (const auto current = weekendAround(today, locale)) {
        chosen = last ? weekendBefore(current->first, locale) : current;
    } else {
        chosen = weekendBefore(today, locale);
    }
    if (!chosen)
        return std::nullopt;
    const QDateTime start = chosen->first.startOfDay(context.calendar.zone);
    const QDateTime end = chosen->second.startOfDay(context.calendar.zone);
    return make(start, end, DateRangeLabel::forRange(start, end, context.calendar), 2);
}

QString relativeLabel(Unit u, bool last, const QDateTime &start, const QDateTime &end, const Context &context)
{
    switch (u) {
    case Unit::Week: return last ? QCoreApplication::translate("SearchDates", "Last week", "A search date.") : QCoreApplication::translate("SearchDates", "This week", "A search date.");
    case Unit::Month: return monthLabel(start, context);
    case Unit::Year: return QString::number(context.calendar.year(start));
    case Unit::Day: break;
    }
    return DateRangeLabel::forRange(start, end, context.calendar);
}

/// "today", "yesterday", "this week", "last month", "this year", "last weekend", "last june", "recently".
std::optional<Match> relative(const Words &words, const Context &context)
{
    if (words.isEmpty())
        return std::nullopt;
    const QDateTime today = context.calendar.startOfDay(context.now);
    const QString &first = words.first();
    if (first == u"today")
        return make(today, today.addDays(1), QCoreApplication::translate("SearchDates", "Today", "A search date: today."), 1);
    if (first == u"yesterday")
        return make(today.addDays(-1), today, QCoreApplication::translate("SearchDates", "Yesterday", "A search date: yesterday."), 1);
    if (first == u"recent" || first == u"recently" || first == u"lately")
        return make(today.addDays(-30), today.addDays(1), QCoreApplication::translate("SearchDates", "Last 30 days", "A search date: the last 30 days."), 1);
    if (first == u"this" || first == u"last" || first == u"past" || first == u"previous") {
        if (words.size() < 2)
            return std::nullopt;
        const bool isThis = first == u"this";
        if (words[1] == u"weekend" || words[1] == u"weekends")
            return weekend(!isThis, context);
        if (!isThis) {
            if (const auto m = month(words[1], context.calendar.locale)) {
                // "last june": the last June that is over.
                const int current = context.calendar.month(context.now);
                const int y = *m < current ? context.currentYear() : context.currentYear() - 1;
                const auto r = range(date(y, *m, 1, context), Unit::Month, 1);
                if (!r)
                    return std::nullopt;
                return Match{r->first, r->second, monthLabel(r->first, context), 2};
            }
        }
        const auto u = unit(words[1]);
        if (!u)
            return std::nullopt;
        const auto [intervalStart, intervalEnd] = interval(*u, context.now, context);
        Q_UNUSED(intervalEnd)
        const QDateTime start = isThis ? intervalStart : add(intervalStart, *u, -1);
        const QDateTime end = add(start, *u, 1);
        return make(start, end, relativeLabel(*u, !isThis, start, end, context), 2);
    }
    return std::nullopt;
}

/// "3 years ago", "two weeks ago", "a month ago"; "last 10 days", "past 2 weeks", "past three months".
std::optional<Match> relativeCount(const Words &words, const Context &context)
{
    const QDateTime tomorrow = context.calendar.startOfDay(context.now).addDays(1);
    if (words.size() >= 3 && (words[0] == u"last" || words[0] == u"past" || words[0] == u"previous")) {
        const auto n = number(words[1]);
        const auto u = unit(words[2]);
        if (n && *n > 0 && *n <= 100 && u)
            return combined(add(tomorrow, *u, -*n), tomorrow, 3, context);
    }
    if (words.size() >= 3 && words[2] == u"ago") {
        const auto n = number(words[0]);
        const auto u = unit(words[1]);
        if (n && *n > 0 && *n <= 100 && u) {
            const QDateTime then = add(context.now, *u, -*n);
            const auto [start, end] = interval(*u, then, context);
            const QString label = *u == Unit::Year    ? QString::number(context.calendar.year(start))
                                  : *u == Unit::Month ? monthLabel(start, context)
                                                      : DateRangeLabel::forRange(start, end, context.calendar);
            return make(start, end, label, 3);
        }
    }
    return std::nullopt;
}

std::optional<Match> singleDate(const Words &words, const Context &context)
{
    if (words.isEmpty())
        return std::nullopt;
    static const QList<Parser> parsers{dayMonthYear, monthDayYear, monthYear, isoDate, seasonParser, holiday, yearParser};
    std::optional<Match> best;
    for (const auto &parser : parsers) {
        if (auto found = parser(words, context); found && (!best || found->length > best->length))
            best = found;
    }
    return best;
}

/// "between 2018 and 2020", "between june 2020 and march 2021".
std::optional<Match> between(const Words &words, const Context &context)
{
    if (words.isEmpty() || words.first() != u"between")
        return std::nullopt;
    const int andIndex = int(words.indexOf(u"and"_s));
    if (andIndex <= 1)
        return std::nullopt;
    const Words first = words.mid(1, andIndex - 1);
    const Words second = words.mid(andIndex + 1);
    const auto start = singleDate(first, context);
    if (!start || start->length != first.size())
        return std::nullopt;
    const auto end = singleDate(second, context);
    if (!end)
        return std::nullopt;
    return combined(start->start, end->end, 2 + start->length + end->length, context);
}

struct Components
{
    int years = 0, months = 0, days = 0;
    qint64 hours = 0, minutes = 0;
};

/// The difference between two moments in the calendar's largest units first (as Foundation's `dateComponents`).
Components components(const QDateTime &from, const QDateTime &to, const Context &context)
{
    const QDateTime s = context.calendar.inZone(from);
    const QDateTime e = context.calendar.inZone(to);
    Components c;
    c.years = e.date().year() - s.date().year();
    if (s.addYears(c.years) > e)
        --c.years;
    QDateTime t = s.addYears(c.years);
    c.months = (e.date().year() - t.date().year()) * 12 + e.date().month() - t.date().month();
    if (t.addMonths(c.months) > e)
        --c.months;
    t = t.addMonths(c.months);
    c.days = int(t.date().daysTo(e.date()));
    if (t.addDays(c.days) > e)
        --c.days;
    t = t.addDays(c.days);
    const qint64 seconds = t.secsTo(e);
    c.hours = seconds / 3600;
    c.minutes = (seconds % 3600) / 60;
    return c;
}

} // namespace

bool Context::isSouthern() const
{
    static const QSet<QString> southern{u"AR"_s, u"AU"_s, u"BO"_s, u"BR"_s, u"BW"_s, u"CL"_s, u"FJ"_s,
                                        u"LS"_s, u"MG"_s, u"MU"_s, u"MZ"_s, u"NA"_s, u"NZ"_s, u"PE"_s,
                                        u"PY"_s, u"SZ"_s, u"UY"_s, u"ZA"_s, u"ZM"_s, u"ZW"_s};
    return southern.contains(QLocale::territoryToCode(calendar.locale.territory()));
}

SearchFilter Match::filter() const
{
    return SearchFilter::dateRange(double(start.toSecsSinceEpoch()), double(end.toSecsSinceEpoch()), label);
}

std::optional<int> number(const QString &word)
{
    bool ok = false;
    const int value = word.toInt(&ok);
    if (ok)
        return value;
    static const QRegularExpression ordinal(u"(st|nd|rd|th|\\.)$"_s);
    QString stripped = word;
    stripped.remove(ordinal);
    if (stripped != word) {
        const int v = stripped.toInt(&ok);
        if (ok)
            return v;
    }
    static const QHash<QString, int> words{
        {u"one"_s, 1},   {u"two"_s, 2},    {u"three"_s, 3}, {u"four"_s, 4},     {u"five"_s, 5},
        {u"six"_s, 6},   {u"seven"_s, 7},  {u"eight"_s, 8}, {u"nine"_s, 9},     {u"ten"_s, 10},
        {u"eleven"_s, 11}, {u"twelve"_s, 12}, {u"a"_s, 1},   {u"an"_s, 1},
    };
    const auto it = words.constFind(word);
    if (it != words.constEnd())
        return *it;
    return std::nullopt;
}

std::optional<int> month(const QString &word, const QLocale &locale)
{
    bool isNumber = false;
    (void)word.toInt(&isNumber);
    if (word.size() < 3 || isNumber)
        return std::nullopt;
    QString cleaned = word;
    cleaned.remove(u'.');
    const QString folded = FuzzyMatch::fold(cleaned);
    for (const QLocale &symbols : {locale, QLocale(QLocale::English, QLocale::UnitedStates)}) {
        for (int m = 1; m <= 12; ++m) {
            if (FuzzyMatch::fold(symbols.monthName(m, QLocale::LongFormat)) == folded ||
                FuzzyMatch::fold(symbols.standaloneMonthName(m, QLocale::LongFormat)) == folded)
                return m;
        }
        if (folded.size() >= 3) {
            for (int m = 1; m <= 12; ++m) {
                if (FuzzyMatch::fold(symbols.monthName(m, QLocale::LongFormat)).startsWith(folded))
                    return m;
            }
        }
        for (int m = 1; m <= 12; ++m) {
            QString shortName = symbols.monthName(m, QLocale::ShortFormat);
            shortName.remove(u'.');
            if (FuzzyMatch::fold(shortName) == folded)
                return m;
        }
    }
    // "sept" is the one abbreviation of four letters people use.
    return folded == u"sept" ? std::optional(9) : std::nullopt;
}

std::optional<std::pair<QDateTime, QDateTime>> yearRange(int y, const Context &context)
{
    return range(date(y, 1, 1, context), Unit::Year, 1);
}

std::optional<Match> match(const QStringList &words, int index, const Context &context)
{
    if (index < 0 || index >= words.size())
        return std::nullopt;
    const Words rest = words.mid(index);
    static const QList<Parser> parsers{between,      yearSpan,    relativeCount, relative, holiday, seasonParser,
                                       dayMonthYear, monthDayYear, monthYear,    isoDate,  decade,  yearParser};
    std::optional<Match> best;
    for (const auto &parser : parsers) {
        if (auto found = parser(rest, context); found && found->length > (best ? best->length : 0))
            best = found;
    }
    return best;
}

QString describe(const QDateTime &start, const QDateTime &end, const Context &context)
{
    const QDate first = context.calendar.inZone(start).date();
    const QDateTime yearStart = QDate(first.year(), 1, 1).startOfDay(context.calendar.zone);
    if (yearStart == start && yearStart.addYears(1) == end)
        return QString::number(first.year());
    const QDateTime monthStart = QDate(first.year(), first.month(), 1).startOfDay(context.calendar.zone);
    if (monthStart == start && monthStart.addMonths(1) == end)
        return monthLabel(start, context);
    return DateRangeLabel::forRange(start, end, context.calendar);
}

std::optional<SearchFilter> shifted(const QDateTime &start, const QDateTime &end, const QString &label, int step,
                                    const Context &context)
{
    const Components c = components(start, end, context);
    const QDate first = context.calendar.inZone(start).date();
    const bool startsYear = first.month() == 1 && first.day() == 1;
    const bool startsMonth = first.day() == 1;
    const bool wholeDays = c.hours == 0 && c.minutes == 0;
    Unit u = Unit::Year;
    int amount = 1;
    if (startsYear && wholeDays && c.months == 0 && c.days == 0 && c.years > 0) {
        amount = c.years;
    } else if (startsMonth && wholeDays && c.years == 0 && c.months == 1 && c.days == 0) {
        u = Unit::Month;
    } else if (wholeDays && c.years == 0 && c.months == 0 && c.days == 7) {
        u = Unit::Week;
    }
    const QDateTime newStart = add(start, u, step * amount);
    const QDateTime newEnd = add(end, u, step * amount);
    if (newEnd <= newStart)
        return std::nullopt;
    QString newLabel;
    static const QRegularExpression trailingYear(u"\\d{4}$"_s);
    const auto yearMatch = trailingYear.match(label);
    if (u == Unit::Year && amount == 1 && yearMatch.hasMatch()) {
        newLabel = label.left(yearMatch.capturedStart()) + QString::number(yearMatch.captured().toInt() + step);
    } else {
        newLabel = describe(newStart, newEnd, context);
    }
    return SearchFilter::dateRange(double(newStart.toSecsSinceEpoch()), double(newEnd.toSecsSinceEpoch()), newLabel);
}

} // namespace ncp::domain::SearchDates
