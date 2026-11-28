// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosDomain/Memories.swift, MemoryAlbums.swift.

#include "Memories.h"

#include <QCoreApplication>
#include <QHash>
#include <QMap>

#include <algorithm>
#include <cmath>

using namespace Qt::StringLiterals;

namespace ncp::domain {

QString Memory::kindName() const
{
    switch (kind) {
    case Kind::YearsAgo: return u"onthisday"_s;
    case Kind::Trip: return u"trip"_s;
    case Kind::YearRecap: return u"recap"_s;
    }
    return {};
}

namespace Memories {

static QDateTime toDate(double seconds, const CalendarContext &calendar)
{
    return calendar.fromSeconds(seconds);
}

std::vector<Window> onThisDayWindows(const QDateTime &now, const CalendarContext &calendar)
{
    const QDateTime local = calendar.inZone(now);
    const int year = local.date().year();
    std::vector<Window> windows;
    for (int yearsAgo = 1; yearsAgo <= onThisDayYears; ++yearsAgo) {
        const QDateTime anchor = local.addYears(-yearsAgo);
        const QDateTime first = anchor.addDays(-onThisDayWindowDays);
        const QDateTime end = calendar.startOfDay(anchor).addDays(onThisDayWindowDays + 1);
        const QDateTime start = calendar.startOfDay(first);
        if (!anchor.isValid() || start >= end)
            continue;
        windows.push_back({year - anchor.date().year(), double(start.toSecsSinceEpoch()), double(end.toSecsSinceEpoch())});
    }
    return windows;
}

std::optional<int> isOnThisDay(double timestamp, const QDateTime &now, const CalendarContext &calendar)
{
    for (const auto &window : onThisDayWindows(now, calendar)) {
        if (window.contains(timestamp))
            return window.yearsAgo;
    }
    return std::nullopt;
}

QString yearsAgoTitle(int years)
{
    return QCoreApplication::translate("Memories", "%n year(s) ago", "Title of an On this day memory.", years);
}

std::vector<Memory> onThisDay(const std::vector<MemoryItem> &items, const QDateTime &now, const CalendarContext &calendar)
{
    const auto windows = onThisDayWindows(now, calendar);
    QMap<int, std::vector<MemoryItem>> groups;
    for (const auto &item : items) {
        for (const auto &window : windows) {
            if (window.contains(item.timestamp)) {
                groups[window.yearsAgo].push_back(item);
                break;
            }
        }
    }
    std::vector<Memory> result;
    for (auto it = groups.begin(); it != groups.end(); ++it) {
        auto members = it.value();
        std::stable_sort(members.begin(), members.end(), [](const MemoryItem &a, const MemoryItem &b) { return a.timestamp < b.timestamp; });
        if (members.empty())
            continue;
        const auto favorite = std::find_if(members.begin(), members.end(), [](const MemoryItem &m) { return m.isFavorite; });
        const MemoryItem &cover = favorite != members.end() ? *favorite : members[members.size() / 2];
        Memory memory;
        memory.id = u"years-"_s + QString::number(it.key());
        memory.kind = Memory::Kind::YearsAgo;
        memory.number = it.key();
        memory.title = yearsAgoTitle(it.key());
        memory.start = members.front().timestamp;
        memory.end = members.back().timestamp;
        memory.cover = cover.fileId;
        for (const auto &m : members)
            memory.items.append(m.fileId);
        result.push_back(std::move(memory));
    }
    return result;
}

std::optional<QString> dateLine(const Memory &memory, const CalendarContext &calendar)
{
    const QString dates = DateRangeLabel::string(toDate(memory.start, calendar), toDate(memory.end, calendar), calendar);
    if (dates == memory.title)
        return std::nullopt;
    return dates;
}

QString tripTitle(const std::vector<MemoryItem> &cluster, const CalendarContext &calendar)
{
    QHash<QString, int> counts;
    for (const auto &item : cluster) {
        if (!item.place.isEmpty())
            counts[item.place] += 1;
    }
    std::vector<std::pair<QString, int>> ranked;
    for (auto it = counts.cbegin(); it != counts.cend(); ++it)
        ranked.emplace_back(it.key(), it.value());
    std::sort(ranked.begin(), ranked.end(), [](const auto &a, const auto &b) {
        return a.second != b.second ? a.second > b.second : a.first < b.first;
    });
    if (!ranked.empty()) {
        if (ranked.size() > 1 && ranked[1].second * 2 >= ranked[0].second)
            return ranked[0].first + u" & "_s + ranked[1].first;
        return ranked[0].first;
    }
    if (cluster.empty())
        return {};
    return DateRangeLabel::string(toDate(cluster.front().timestamp, calendar), toDate(cluster.back().timestamp, calendar), calendar);
}

std::vector<Memory> trips(std::vector<MemoryItem> items, const CalendarContext &calendar)
{
    std::stable_sort(items.begin(), items.end(), [](const MemoryItem &a, const MemoryItem &b) { return a.timestamp < b.timestamp; });
    std::vector<std::vector<MemoryItem>> clusters;
    for (const auto &item : items) {
        if (!clusters.empty() && item.timestamp - clusters.back().back().timestamp <= tripGap)
            clusters.back().push_back(item);
        else
            clusters.push_back({item});
    }
    std::vector<Memory> result;
    for (auto it = clusters.rbegin(); it != clusters.rend(); ++it) {
        const auto &cluster = *it;
        if (int(cluster.size()) < tripMinimum)
            continue;
        const double start = cluster.front().timestamp;
        const double end = cluster.back().timestamp;
        const double middle = start + (end - start) / 2;
        const auto cover = std::min_element(cluster.begin(), cluster.end(), [&](const MemoryItem &a, const MemoryItem &b) {
            return std::abs(a.timestamp - middle) < std::abs(b.timestamp - middle);
        });
        Memory memory;
        memory.id = u"trip-"_s + QString::number(qint64(start));
        memory.kind = Memory::Kind::Trip;
        memory.title = tripTitle(cluster, calendar);
        memory.start = start;
        memory.end = end;
        memory.cover = cover->fileId;
        for (const auto &m : cluster)
            memory.items.append(m.fileId);
        result.push_back(std::move(memory));
    }
    return result;
}

namespace {
/// d8-quality: the year and month of many timestamps with one calendar conversion per month met instead of one per
/// item (the year recap over 100 000 photos took 415 ms, nearly all of it in time-zone conversions).
class MonthOf
{
public:
    explicit MonthOf(const CalendarContext &calendar)
        : m_calendar(calendar)
    {
    }
    std::pair<int, int> operator()(double seconds)
    {
        if (seconds >= m_start && seconds < m_end)
            return m_value;
        const QDateTime date = m_calendar.fromSeconds(seconds);
        m_value = {m_calendar.year(date), m_calendar.month(date)};
        const auto start = m_calendar.date(m_value.first, m_value.second, 1);
        const auto next = m_value.second == 12 ? m_calendar.date(m_value.first + 1, 1, 1) : m_calendar.date(m_value.first, m_value.second + 1, 1);
        if (start && next && double(start->toSecsSinceEpoch()) <= seconds && seconds < double(next->toSecsSinceEpoch())) {
            m_start = double(start->toSecsSinceEpoch());
            m_end = double(next->toSecsSinceEpoch());
        } else {
            m_start = m_end = 0;
        }
        return m_value;
    }

private:
    const CalendarContext &m_calendar;
    double m_start = 0;
    double m_end = 0;
    std::pair<int, int> m_value;
};
} // namespace

std::optional<Memory> yearRecap(const std::vector<MemoryItem> &items, std::optional<int> wanted, const CalendarContext &calendar)
{
    MonthOf monthOf(calendar);
    QMap<int, std::vector<MemoryItem>> byYear;
    for (const auto &item : items)
        byYear[monthOf(item.timestamp).first].push_back(item);
    QList<int> years;
    if (wanted) {
        years.append(*wanted);
    } else {
        years = byYear.keys();
        std::sort(years.begin(), years.end(), std::greater<>());
    }
    std::optional<int> year;
    for (int candidate : years) {
        if (const auto found = byYear.constFind(candidate); found != byYear.cend() && int(found->size()) >= recapMinimum) {
            year = candidate;
            break;
        }
    }
    if (!year)
        return std::nullopt;
    auto photos = std::move(byYear[*year]);
    std::stable_sort(photos.begin(), photos.end(), [](const MemoryItem &a, const MemoryItem &b) { return a.timestamp < b.timestamp; });
    std::vector<MemoryItem> chosen;
    QSet<qint64> chosenIds;
    for (const auto &item : photos) {
        if (item.isFavorite && int(chosen.size()) < recapHighlights) {
            chosen.push_back(item);
            chosenIds.insert(item.fileId);
        }
    }
    QMap<int, std::vector<MemoryItem>> byMonth;
    for (const auto &item : photos) {
        if (!chosenIds.contains(item.fileId))
            byMonth[monthOf(item.timestamp).second].push_back(item);
    }
    if (!byMonth.isEmpty()) {
        const int quota = std::max(1, (recapHighlights - int(chosen.size())) / int(byMonth.size()));
        for (auto it = byMonth.begin(); it != byMonth.end(); ++it) {
            const auto &members = it.value();
            const int step = std::max(1, int(members.size()) / quota);
            int taken = 0;
            for (int index = 0; index < int(members.size()) && taken < quota; index += step, ++taken) {
                if (int(chosen.size()) >= recapHighlights)
                    continue;
                chosen.push_back(members[size_t(index)]);
                chosenIds.insert(members[size_t(index)].fileId);
            }
        }
    }
    std::stable_sort(chosen.begin(), chosen.end(), [](const MemoryItem &a, const MemoryItem &b) { return a.timestamp < b.timestamp; });
    if (chosen.empty())
        return std::nullopt;
    Memory memory;
    memory.id = u"recap-"_s + QString::number(*year);
    memory.kind = Memory::Kind::YearRecap;
    memory.number = *year;
    memory.title = QCoreApplication::translate("Memories", "%1 in review", "Title of the year recap memory, e.g. 2025 in review.")
                       .arg(QString::number(*year));
    memory.start = chosen.front().timestamp;
    memory.end = chosen.back().timestamp;
    memory.cover = chosen[chosen.size() / 2].fileId;
    for (const auto &m : chosen)
        memory.items.append(m.fileId);
    return memory;
}

QString albumName(const Memory &memory, const QSet<QString> &existing, const CalendarContext &calendar)
{
    QString base = memory.kind == Memory::Kind::YearsAgo
                       ? DateRangeLabel::string(toDate(memory.start, calendar), toDate(memory.end, calendar), calendar)
                       : memory.title;
    base = base.replace(u'/', u'-').trimmed();
    if (base.isEmpty())
        base = memory.title.isEmpty() ? memory.id : memory.title;
    QString name = base;
    int counter = 2;
    while (existing.contains(name))
        name = base + u" ("_s + QString::number(counter++) + u')';
    return name;
}

} // namespace Memories

} // namespace ncp::domain
