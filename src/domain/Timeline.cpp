// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Timeline.h"

#include "DateText.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QLocale>
#include <QTimeZone>

#include <algorithm>
#include <cmath>

namespace ncp::domain {

namespace Timeline {

std::vector<TimelineMonth> group(const std::vector<double> &timestamps, const std::function<int(double)> &utcOffset)
{
    std::vector<TimelineMonth> months;
    int currentMonth = -1, currentDay = -1;
    int monthStart = 0, dayStart = 0;
    QDate monthDate, dayDate;
    std::vector<TimelineDay> days;
    // The current day as a half-open interval of Unix seconds: the calendar is asked once per day, not per item.
    double dayLower = INFINITY, dayUpper = -INFINITY;

    auto closeDay = [&](int end) {
        if (currentDay >= 0 && end > dayStart)
            days.push_back({currentDay, dayDate, {dayStart, end}});
    };
    auto closeMonth = [&](int end) {
        if (currentMonth >= 0 && end > monthStart) {
            closeDay(end);
            months.push_back({currentMonth, monthDate, {monthStart, end}, std::move(days)});
            days.clear();
        }
    };

    // The UTC offset of local time is asked only when a time leaves the interval between two time-zone transitions
    // (DST); days are plain arithmetic on the shifted time.
    const QTimeZone zone = QTimeZone::systemTimeZone();
    double offsetFrom = INFINITY, offsetTo = -INFINITY;
    int offset = 0;
    auto offsetAt = [&](double stamp) {
        if (utcOffset)
            return utcOffset(stamp);
        if (stamp < offsetFrom || stamp >= offsetTo) {
            const auto at = QDateTime::fromSecsSinceEpoch(qint64(std::floor(stamp)), QTimeZone::UTC);
            offset = zone.offsetFromUtc(at);
            const auto previous = zone.previousTransition(at.addSecs(1));
            const auto next = zone.nextTransition(at);
            offsetFrom = previous.atUtc.isValid() ? double(previous.atUtc.toSecsSinceEpoch()) : -1e18;
            offsetTo = next.atUtc.isValid() ? double(next.atUtc.toSecsSinceEpoch()) : 1e18;
        }
        return offset;
    };

    const int count = int(timestamps.size());
    for (int index = 0; index < count; ++index) {
        const double stamp = timestamps[size_t(index)];
        if (stamp >= dayLower && stamp < dayUpper)
            continue;
        const int off = offsetAt(stamp);
        const qint64 localDay = qint64(std::floor((stamp + off) / 86400.0));
        const QDate date = QDate::fromJulianDay(2440588 + localDay);
        const int monthKey = date.year() * 100 + date.month();
        const int dayKey = monthKey * 100 + date.day();
        // The day as an interval of Unix seconds, never wider than the offset interval it was computed in.
        dayLower = std::max(double(localDay * 86400 - off), utcOffset ? -INFINITY : offsetFrom);
        dayUpper = std::min(double((localDay + 1) * 86400 - off), utcOffset ? INFINITY : offsetTo);
        if (monthKey != currentMonth) {
            closeMonth(index);
            currentMonth = monthKey;
            monthStart = index;
            monthDate = QDate(date.year(), date.month(), 1);
            currentDay = dayKey;
            dayStart = index;
            dayDate = date;
        } else if (dayKey != currentDay) {
            closeDay(index);
            currentDay = dayKey;
            dayStart = index;
            dayDate = date;
        }
    }
    closeMonth(count);
    return months;
}

std::vector<TimelineSection> sections(const std::vector<TimelineMonth> &months, Granularity granularity)
{
    std::vector<TimelineSection> result;
    switch (granularity) {
    case Granularity::Day:
        for (const auto &month : months) {
            for (size_t i = 0; i < month.days.size(); ++i) {
                const auto &day = month.days[i];
                result.push_back({day.id, day.date, day.range, Granularity::Day, i == 0, month.year()});
            }
        }
        break;
    case Granularity::Month:
        for (const auto &month : months)
            result.push_back({month.id, month.date, month.range, Granularity::Month, true, month.year()});
        break;
    case Granularity::Year:
        for (const auto &month : months) {
            if (!result.empty() && result.back().year == month.year() && result.back().range.upper == month.range.lower)
                result.back().range.upper = month.range.upper;
            else
                result.push_back({month.year(), month.date, month.range, Granularity::Year, true, month.year()});
        }
        break;
    }
    return result;
}

std::vector<YearStart> years(const std::vector<TimelineMonth> &months)
{
    std::vector<YearStart> result;
    for (const auto &month : months) {
        if (result.empty() || result.back().year != month.year())
            result.push_back({month.year(), month.range.lower});
    }
    return result;
}

} // namespace Timeline

namespace HeaderLabel {

QString day(const QDate &date, const QDate &today)
{
    const qint64 ago = date.daysTo(today);
    if (ago == 0)
        return QCoreApplication::translate("Timeline", "Today");
    if (ago == 1)
        return QCoreApplication::translate("Timeline", "Yesterday");
    const QLocale locale;
    if (ago > 1 && ago < 7)
        return locale.dayName(date.dayOfWeek(), QLocale::LongFormat);
    if (date.year() == today.year())
        return locale.toString(date, DateText::weekdayDateFormat(locale));
    return locale.toString(date, QLocale::LongFormat);
}

QString month(const QDate &date)
{
    return QLocale().toString(date, QStringLiteral("MMMM yyyy"));
}

QString year(int year)
{
    return QString::number(year);
}

} // namespace HeaderLabel

namespace LibraryZoom {

const std::vector<double> &tileSizes()
{
    static const std::vector<double> sizes{480, 360, 280, 220, 170, 130, 100, 76, 56, 40};
    return sizes;
}

int defaultLevel()
{
    return 3;
}

int columns(int level, double width)
{
    const auto &sizes = tileSizes();
    level = std::clamp(level, 0, int(sizes.size()) - 1);
    return std::max(1, int(std::round(width / sizes[size_t(level)])));
}

Granularity granularity(int level)
{
    if (level <= 5)
        return Granularity::Day;
    if (level <= 7)
        return Granularity::Month;
    return Granularity::Year;
}

} // namespace LibraryZoom

void GridLayout::update(const std::vector<TimelineSection> &sections, int itemCount, double width, int columns,
                        double spacing, double headerHeight, bool showHeaders)
{
    m_sections = sections;
    m_itemCount = itemCount;
    m_width = width;
    m_columns = std::max(1, columns);
    m_spacing = spacing;
    m_headerHeight = showHeaders ? headerHeight : 0;
    m_cell = std::max(1.0, (width - spacing * (m_columns - 1)) / m_columns);
    m_blocks.clear();
    // Without sections (an album without dates) all items form one block.
    if (m_sections.empty() && itemCount > 0)
        m_sections.push_back({0, {}, {0, itemCount}, Granularity::Day, true, 0});
    double y = 0;
    for (const auto &section : m_sections) {
        const int rows = (section.range.count() + m_columns - 1) / m_columns;
        Block block;
        block.top = y;
        block.itemsTop = y + m_headerHeight;
        block.bottom = block.itemsTop + rows * m_cell + std::max(0, rows - 1) * spacing;
        block.range = section.range;
        block.rows = rows;
        m_blocks.push_back(block);
        y = block.bottom + spacing;
    }
    m_height = m_blocks.empty() ? 0 : m_blocks.back().bottom;
}

int GridLayout::sectionOf(int index) const
{
    auto it = std::upper_bound(m_blocks.begin(), m_blocks.end(), index,
                               [](int i, const Block &block) { return i < block.range.lower; });
    if (it == m_blocks.begin())
        return -1;
    const int section = int(std::distance(m_blocks.begin(), it)) - 1;
    return m_blocks[size_t(section)].range.contains(index) ? section : -1;
}

QRectF GridLayout::rectForItem(int index) const
{
    const int section = sectionOf(index);
    if (section < 0)
        return {};
    const auto &block = m_blocks[size_t(section)];
    const int local = index - block.range.lower;
    const int row = local / m_columns;
    const int column = local % m_columns;
    return {column * (m_cell + m_spacing), block.itemsTop + row * (m_cell + m_spacing), m_cell, m_cell};
}

int GridLayout::sectionAt(double y) const
{
    if (m_blocks.empty())
        return -1;
    auto it = std::upper_bound(m_blocks.begin(), m_blocks.end(), y, [](double v, const Block &block) { return v < block.top; });
    if (it == m_blocks.begin())
        return 0;
    return int(std::distance(m_blocks.begin(), it)) - 1;
}

double GridLayout::sectionTop(int section) const
{
    if (section < 0 || section >= int(m_blocks.size()))
        return 0;
    return m_blocks[size_t(section)].top;
}

int GridLayout::itemAt(double x, double y) const
{
    const int section = sectionAt(y);
    if (section < 0)
        return -1;
    const auto &block = m_blocks[size_t(section)];
    if (y < block.itemsTop || y >= block.bottom)
        return -1;
    const int row = int((y - block.itemsTop) / (m_cell + m_spacing));
    const int column = int(x / (m_cell + m_spacing));
    if (column < 0 || column >= m_columns)
        return -1;
    const int index = block.range.lower + row * m_columns + column;
    return block.range.contains(index) ? index : -1;
}

Range GridLayout::itemsIn(double top, double bottom) const
{
    if (m_blocks.empty())
        return {};
    int first = -1, last = -1;
    for (int s = std::max(0, sectionAt(top)); s < int(m_blocks.size()); ++s) {
        const auto &block = m_blocks[size_t(s)];
        if (block.top >= bottom)
            break;
        if (block.bottom <= top)
            continue;
        const double rowHeight = m_cell + m_spacing;
        const int firstRow = std::max(0, int((top - block.itemsTop) / rowHeight));
        const int lastRow = std::min(block.rows - 1, int((bottom - block.itemsTop) / rowHeight));
        if (lastRow < firstRow)
            continue;
        const int a = block.range.lower + firstRow * m_columns;
        const int b = std::min(block.range.upper, block.range.lower + (lastRow + 1) * m_columns);
        if (first < 0)
            first = a;
        last = b;
    }
    if (first < 0)
        return {};
    return {first, last};
}

std::vector<GridLayout::Header> GridLayout::headersIn(double top, double bottom) const
{
    std::vector<Header> result;
    if (m_headerHeight <= 0)
        return result;
    for (int s = std::max(0, sectionAt(top)); s < int(m_blocks.size()); ++s) {
        const auto &block = m_blocks[size_t(s)];
        if (block.top >= bottom)
            break;
        if (block.itemsTop > top || block.bottom > top)
            result.push_back({s, block.top, m_headerHeight});
    }
    return result;
}

int GridLayout::itemAbove(int index) const
{
    const QRectF rect = rectForItem(index);
    if (rect.isNull())
        return index;
    const int found = itemAt(rect.center().x(), rect.top() - m_spacing - m_cell / 2);
    if (found >= 0)
        return found;
    // Across a header: the same column in the previous section's last row, or its last item.
    const int section = sectionOf(index);
    if (section <= 0)
        return index;
    const auto &previous = m_blocks[size_t(section - 1)];
    const int column = (index - m_blocks[size_t(section)].range.lower) % m_columns;
    const int candidate = previous.range.lower + (previous.rows - 1) * m_columns + column;
    return std::min(candidate, previous.range.upper - 1);
}

int GridLayout::itemBelow(int index) const
{
    const QRectF rect = rectForItem(index);
    if (rect.isNull())
        return index;
    const int found = itemAt(rect.center().x(), rect.bottom() + m_spacing + m_cell / 2);
    if (found >= 0)
        return found;
    const int section = sectionOf(index);
    if (section < 0)
        return index;
    const auto &block = m_blocks[size_t(section)];
    const int row = (index - block.range.lower) / m_columns;
    if (row < block.rows - 1)
        return block.range.upper - 1; // last row is short
    if (section + 1 >= int(m_blocks.size()))
        return index;
    const auto &next = m_blocks[size_t(section + 1)];
    const int column = (index - block.range.lower) % m_columns;
    return std::min(next.range.lower + column, next.range.upper - 1);
}

int previewBucket(double pixels)
{
    // The server rounds up to these; 0.8 tolerance so a tile slightly larger than a bucket still uses it.
    for (const int bucket : {64, 256, 1024}) {
        if (pixels <= bucket / 0.8)
            return bucket;
    }
    return 4096;
}

} // namespace ncp::domain
