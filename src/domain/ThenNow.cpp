// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosDomain/ThenAndNow.swift, TimeLapsePlan.swift.

#include "ThenNow.h"

#include <QMap>
#include <QSet>

#include <algorithm>
#include <cmath>
#include <map>
#include <tuple>

namespace ncp::domain {

int ThenNowSpot::itemCount() const
{
    int total = 0;
    for (const auto &year : years)
        total += int(year.items.size());
    return total;
}

QList<qint64> ThenNowSpot::allItems() const
{
    QList<qint64> result;
    for (const auto &year : years)
        result += year.items;
    return result;
}

QList<qint64> ThenNowSpot::covers() const
{
    QList<qint64> result;
    for (const auto &year : years)
        result.append(year.cover());
    return result;
}

namespace ThenNow {

namespace {

bool olderFirst(const LocatedItem &a, const LocatedItem &b)
{
    return std::tie(a.timestamp, a.fileId) < std::tie(b.timestamp, b.fileId);
}

/// The photos of each year of a spot, best first: the anchor, favourites, then the photos nearest its middle.
std::optional<ThenNowSpot> spotOf(const std::vector<LocatedItem> &items, std::optional<qint64> anchor,
                                  const CalendarContext &calendar)
{
    std::map<int, std::vector<LocatedItem>> byYear;
    for (const auto &item : items)
        byYear[calendar.fromSeconds(item.timestamp).date().year()].push_back(item);
    if (int(byYear.size()) < minimumYears)
        return std::nullopt;
    GeoCentroid centroid;
    for (const auto &item : items)
        centroid.add(item.coordinate);
    const auto center = centroid.value();
    if (!center)
        return std::nullopt;
    ThenNowSpot spot;
    for (auto &[year, members] : byYear) {
        std::sort(members.begin(), members.end(), [&](const LocatedItem &a, const LocatedItem &b) {
            const auto aKey = std::make_pair(a.fileId == anchor ? 0 : 1, a.isFavorite ? 0 : 1);
            const auto bKey = std::make_pair(b.fileId == anchor ? 0 : 1, b.isFavorite ? 0 : 1);
            if (aKey != bKey)
                return aKey < bKey;
            const double aDistance = a.coordinate.distance(*center);
            const double bDistance = b.coordinate.distance(*center);
            if (aDistance != bDistance)
                return aDistance < bDistance;
            return std::tie(a.timestamp, a.fileId) > std::tie(b.timestamp, b.fileId);
        });
        ThenNowSpot::Year entry;
        entry.year = year;
        for (const auto &member : members)
            entry.items.append(member.fileId);
        spot.years.append(entry);
    }
    const auto oldest = *std::min_element(items.begin(), items.end(), olderFirst);
    const LocatedItem *seed = &oldest;
    if (anchor) {
        for (const auto &item : items) {
            if (item.fileId == *anchor) {
                seed = &item;
                break;
            }
        }
    }
    QStringList places, countries;
    for (const auto &item : items) {
        places.append(item.place);
        countries.append(item.countryCode);
    }
    spot.id = QStringLiteral("spot-%1").arg(seed->fileId);
    spot.center = *center;
    spot.placeName = mostFrequent(places);
    spot.countryCode = mostFrequent(countries);
    return spot;
}

auto rank(const ThenNowSpot &spot)
{
    const int first = spot.years.isEmpty() ? 0 : spot.years.first().year;
    const int last = spot.years.isEmpty() ? 0 : spot.years.last().year;
    return std::make_tuple(int(spot.years.size()), last - first, last, spot.itemCount(), spot.id);
}

QList<qint64> leading(qint64 id, const QList<qint64> &items)
{
    QList<qint64> result{id};
    for (const auto other : items) {
        if (other != id)
            result.append(other);
    }
    return result;
}

} // namespace

std::vector<ThenNowSpot> spots(const std::vector<LocatedItem> &items, const CalendarContext &calendar)
{
    std::vector<LocatedItem> sorted;
    for (const auto &item : items) {
        if (item.coordinate.isValid())
            sorted.push_back(item);
    }
    std::sort(sorted.begin(), sorted.end(), olderFirst);
    std::vector<GeoCoordinate> seeds;
    std::vector<std::vector<LocatedItem>> members;
    GeoGrid grid(radius);
    for (const auto &item : sorted) {
        int nearest = -1;
        double nearestDistance = 0;
        for (const int index : grid.candidates(item.coordinate)) {
            const double distance = seeds[size_t(index)].distance(item.coordinate);
            if (distance > radius)
                continue;
            if (nearest < 0 || std::tie(distance, index) < std::tie(nearestDistance, nearest)) {
                nearest = index;
                nearestDistance = distance;
            }
        }
        if (nearest >= 0) {
            members[size_t(nearest)].push_back(item);
        } else {
            grid.insert(int(seeds.size()), item.coordinate);
            seeds.push_back(item.coordinate);
            members.push_back({item});
        }
    }
    std::vector<ThenNowSpot> result;
    for (const auto &group : members) {
        if (auto spot = spotOf(group, std::nullopt, calendar))
            result.push_back(std::move(*spot));
    }
    std::sort(result.begin(), result.end(), [](const ThenNowSpot &a, const ThenNowSpot &b) { return rank(a) > rank(b); });
    return result;
}

std::optional<ThenNowSpot> spotAround(const LocatedItem &item, const std::vector<LocatedItem> &nearby,
                                      const CalendarContext &calendar)
{
    if (!item.coordinate.isValid())
        return std::nullopt;
    std::vector<LocatedItem> close;
    for (const auto &other : nearby) {
        if (other.fileId != item.fileId && other.coordinate.isValid() && other.coordinate.distance(item.coordinate) <= radius)
            close.push_back(other);
    }
    close.push_back(item);
    return spotOf(close, item.fileId, calendar);
}

std::vector<ThenNowSpot> distinctPlaces(const std::vector<ThenNowSpot> &spots, int limit)
{
    QSet<QString> seen;
    std::vector<ThenNowSpot> result;
    for (const auto &spot : spots) {
        if (int(result.size()) >= limit)
            break;
        if (!spot.placeName.isEmpty()) {
            if (seen.contains(spot.placeName))
                continue;
            seen.insert(spot.placeName);
        }
        result.push_back(spot);
    }
    return result;
}

QList<qint64> compared(const ThenNowSpot::Year &year, int limit)
{
    const auto &items = year.items;
    if (items.size() <= limit || limit <= 1)
        return items.mid(0, std::max(limit, 1));
    const int head = limit / 2;
    const int rest = int(items.size()) - head;
    const int tail = limit - head;
    QList<qint64> result = items.mid(0, head);
    for (int index = 0; index < tail; ++index)
        result.append(items[head + index * rest / tail]);
    return result;
}

ThenNowSpot alignedYears(const ThenNowSpot &spot, std::optional<int> anchorYear, int anchorCandidates,
                         const std::function<std::optional<double>(qint64, qint64)> &distance)
{
    if (spot.years.isEmpty())
        return spot;
    const int wanted = anchorYear.value_or(spot.years.last().year);
    int anchorIndex = -1;
    for (int i = 0; i < spot.years.size(); ++i) {
        if (spot.years[i].year == wanted) {
            anchorIndex = i;
            break;
        }
    }
    if (anchorIndex < 0)
        return spot;
    const auto candidates = spot.years[anchorIndex].items.mid(0, std::max(1, anchorCandidates));
    QList<int> others;
    for (int i = 0; i < spot.years.size(); ++i) {
        if (i != anchorIndex)
            others.append(i);
    }
    QList<QList<qint64>> lists;
    for (const int index : others)
        lists.append(compared(spot.years[index]));

    struct Best
    {
        qint64 anchor = 0;
        double score = 0;
        QList<std::optional<qint64>> picks;
    };
    std::optional<Best> best;
    for (const qint64 anchor : candidates) {
        double score = 0;
        QList<std::optional<qint64>> picks;
        for (const auto &list : lists) {
            std::optional<std::pair<qint64, double>> pick;
            for (const qint64 id : list) {
                const auto value = distance(anchor, id);
                if (!value)
                    continue;
                if (!pick || *value < pick->second || (*value == pick->second && id < pick->first))
                    pick = std::make_pair(id, *value);
            }
            picks.append(pick ? std::optional<qint64>(pick->first) : std::nullopt);
            // A year that cannot be compared costs as much as an unlike photo.
            score += pick ? pick->second : 1000;
        }
        if (!best || score < best->score)
            best = Best{anchor, score, picks};
    }
    if (!best)
        return spot;
    ThenNowSpot result = spot;
    result.years[anchorIndex].items = leading(best->anchor, spot.years[anchorIndex].items);
    for (int position = 0; position < others.size(); ++position) {
        if (const auto pick = best->picks[position])
            result.years[others[position]].items = leading(*pick, spot.years[others[position]].items);
    }
    return result;
}

QString title(const ThenNowSpot &spot, const QString &fallback, int maximumYears)
{
    QStringList parts{spot.placeName.isEmpty() ? fallback : spot.placeName};
    parts += yearList(spot, maximumYears);
    return parts.join(QStringLiteral(" · "));
}

QStringList yearList(const ThenNowSpot &spot, int maximum)
{
    QStringList years;
    for (const auto &year : spot.years)
        years.append(QString::number(year.year));
    if (years.size() <= maximum || maximum < 2)
        return years;
    QStringList result = years.mid(0, maximum - 1);
    result << QStringLiteral("…") << years.last();
    return result;
}

} // namespace ThenNow

TimeLapsePlan TimeLapsePlan::make(int count, double hold, double fade, double zoom, bool loops)
{
    TimeLapsePlan plan;
    plan.count = std::max(0, count);
    plan.hold = std::max(0.0, hold);
    plan.fade = std::max(0.0, fade);
    plan.zoom = std::max(1.0, zoom);
    plan.loops = loops;
    return plan;
}

TimeLapsePlan TimeLapsePlan::player(int count, bool reduceMotion)
{
    return make(count, 1.8, reduceMotion ? 0.5 : 1.0, reduceMotion ? 1.0 : 1.06, true);
}

double TimeLapsePlan::duration() const
{
    if (count <= 0)
        return 0;
    return loops ? count * segment() : (count - 1) * segment() + hold;
}

TimeLapsePlan::Moment TimeLapsePlan::moment(double time) const
{
    if (count <= 0)
        return {};
    const double total = duration();
    time = std::max(0.0, time);
    if (loops && total > 0)
        time = std::fmod(time, total);
    else
        time = std::min(time, total);
    const double seg = std::max(segment(), 1e-9);
    int index = int(time / seg);
    if (index >= count)
        index = count - 1;
    const double within = time - index * seg;
    const bool isLast = index == count - 1;
    const int next = isLast ? (loops ? 0 : index) : index + 1;
    const double mix = (isLast && !loops) || fade == 0 ? 0 : std::min(1.0, std::max(0.0, (within - hold) / fade));
    // Each photo grows over its own time on screen: from when it starts fading in (`fade` before its segment) until it
    // has faded out, so the zoom goes on smoothly through both cross-fades.
    const double span = hold + 2 * fade;
    const double fromProgress = std::min(1.0, (within + fade) / std::max(span, 1e-9));
    const double toProgress = std::min(1.0, std::max(0.0, within - hold) / std::max(span, 1e-9));
    return Moment{index, next, mix, 1 + (zoom - 1) * fromProgress, 1 + (zoom - 1) * toProgress};
}

std::vector<double> TimeLapsePlan::frameTimes(int framesPerSecond) const
{
    const double total = duration();
    if (framesPerSecond <= 0 || total <= 0)
        return count > 0 ? std::vector<double>{0} : std::vector<double>{};
    const int frames = std::max(1, int(std::ceil(total * framesPerSecond)));
    std::vector<double> result;
    result.reserve(size_t(frames));
    for (int i = 0; i < frames; ++i)
        result.push_back(double(i) / framesPerSecond);
    return result;
}

} // namespace ncp::domain
