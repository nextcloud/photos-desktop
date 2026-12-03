// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosDomain/DeepLink.swift (`DateRangeLabel`).

#include "DateText.h"

#include <QCoreApplication>
#include <QRegularExpression>

using namespace Qt::StringLiterals;

namespace ncp::domain {

QDateTime CalendarContext::fromSeconds(double seconds) const
{
    return QDateTime::fromMSecsSinceEpoch(qint64(seconds * 1000.0), zone);
}

std::optional<QDateTime> CalendarContext::date(int year, int month, int day) const
{
    const QDate value(year, month, day);
    if (!value.isValid())
        return std::nullopt;
    return value.startOfDay(zone);
}

QDateTime CalendarContext::startOfDay(const QDateTime &value) const
{
    return inZone(value).date().startOfDay(zone);
}

namespace DateText {

namespace {

void removeYear(QString &format)
{
    static const QRegularExpression year(u"[,\\s]*y+[年.]?"_s);
    format.remove(year);
    static const QRegularExpression trailing(u"[,\\s]+$"_s);
    format.remove(trailing);
}

} // namespace

QString dateFormat(const QLocale &locale, bool abbreviated, bool withYear)
{
    QString format = locale.dateFormat(QLocale::LongFormat);
    static const QRegularExpression weekdayAfter(u"dddd[,،]?\\s*"_s);
    static const QRegularExpression weekdayBefore(u"\\s*[,،]?\\s*dddd"_s);
    format.remove(weekdayAfter);
    format.remove(weekdayBefore);
    if (abbreviated)
        format.replace(u"MMMM"_s, u"MMM"_s);
    if (!withYear)
        removeYear(format);
    return format.trimmed();
}

QString weekdayDateFormat(const QLocale &locale)
{
    // The long format keeps the weekday where the language puts it ("Montag, 3. März", "Monday, March 3").
    QString format = locale.dateFormat(QLocale::LongFormat);
    removeYear(format);
    if (!format.contains(u"dddd"_s))
        format = u"dddd, "_s + dateFormat(locale, false, false);
    return format.trimmed();
}

QString shortDate(const QDateTime &value, const CalendarContext &calendar)
{
    return calendar.locale.toString(calendar.inZone(value).date(), dateFormat(calendar.locale, true, true));
}

QString dayLabel(const QDateTime &value, const CalendarContext &calendar)
{
    return calendar.locale.toString(calendar.inZone(value).date(), dateFormat(calendar.locale, false, true));
}

QString monthLabel(const QDateTime &value, const CalendarContext &calendar)
{
    return calendar.locale.toString(calendar.inZone(value).date(), u"MMMM yyyy"_s);
}

} // namespace DateText

namespace DateRangeLabel {

QString string(const QDateTime &start, const QDateTime &end, const CalendarContext &calendar)
{
    const QDate first = calendar.inZone(start).date();
    const QDate last = calendar.inZone(end).date();
    if (end <= start || first == last)
        return DateText::shortDate(start, calendar);
    const bool sameYear = first.year() == last.year();
    const QString from = calendar.locale.toString(first, DateText::dateFormat(calendar.locale, true, !sameYear));
    const QString to = calendar.locale.toString(last, DateText::dateFormat(calendar.locale, true, true));
    return QCoreApplication::translate("DateRangeLabel", "%1 – %2", "A range of dates: first day – last day.").arg(from, to);
}

QString forRange(const QDateTime &start, const QDateTime &endExclusive, const CalendarContext &calendar)
{
    const QDateTime last = std::max(start, endExclusive.addSecs(-1));
    return string(start, last, calendar);
}

} // namespace DateRangeLabel

} // namespace ncp::domain
