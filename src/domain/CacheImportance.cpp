// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosDomain/CacheImportance.swift, PhotosDomain/CacheEviction.swift.

#include "CacheImportance.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace ncp::domain {

namespace CacheImportance {

Scorer::Scorer(const QDateTime &now, const QTimeZone &zone)
    : m_now(now.toSecsSinceEpoch())
{
    const QDateTime local = now.toTimeZone(zone);
    m_offset = zone.offsetFromUtc(now);
    m_recentStart = local.addMonths(-recentMonths).toSecsSinceEpoch();
    const QDate today = local.date();
    m_year = today.year();
    for (int offset = 0; offset < upcomingDays; ++offset) {
        const QDate day = today.addDays(offset);
        m_upcoming[offset] = day.month() * 100 + day.day();
        m_upcomingYear[offset] = day.year();
    }
}

std::optional<int> Scorer::daysUntilOnThisDay(qint64 timestamp) const
{
    // Days since the epoch at the zone's offset → a civil date, without a time zone lookup per photo.
    const qint64 seconds = timestamp + m_offset;
    const qint64 days = seconds >= 0 ? seconds / 86'400 : (seconds - 86'399) / 86'400;
    const QDate photo = QDate::fromJulianDay(2'440'588 + days);
    if (photo.year() >= m_year)
        return std::nullopt;
    const int monthDay = photo.month() * 100 + photo.day();
    for (int offset = 0; offset < upcomingDays; ++offset) {
        if (m_upcoming[offset] == monthDay && photo.year() < m_upcomingYear[offset])
            return offset;
    }
    return std::nullopt;
}

Score Scorer::operator()(const Signals &input) const
{
    Score best;
    const auto consider = [&best](double value, Reason reason) {
        if (value > best.score)
            best = {value, reason};
    };
    if (input.timestamp) {
        const qint64 timestamp = *input.timestamp;
        if (const auto days = daysUntilOnThisDay(timestamp))
            consider(1.0 - 0.01 * *days, Reason::OnThisDay);
        const double age = std::max(0.0, double(m_now - timestamp) / 86'400.0);
        if (timestamp >= m_recentStart)
            consider(0.9 * std::pow(0.5, age / recentHalfLife), Reason::Recent);
        if (input.isFavorite)
            consider(0.35 + 0.2 * std::pow(0.5, age / 730.0), Reason::Favorite);
    } else if (input.isFavorite) {
        consider(0.35, Reason::Favorite);
    }
    if (input.viewedAt) {
        const double since = std::max(0.0, double(m_now - *input.viewedAt) / 86'400.0);
        if (since <= viewedWindowDays) {
            const double again = std::min(0.1, 0.025 * std::max(0, input.viewCount - 1));
            consider(0.7 * std::pow(0.5, since / viewedHalfLife) + again, Reason::Viewed);
        }
    }
    if (input.albumViewedAt) {
        const double since = std::max(0.0, double(m_now - *input.albumViewedAt) / 86'400.0);
        if (since <= albumWindowDays)
            consider(0.6 * std::pow(0.5, since / 7.0), Reason::Album);
    }
    if (input.roles & MemoryCover)
        consider(0.65, Reason::MemoryCover);
    if (input.roles & KeyPhoto)
        consider(0.5, Reason::KeyPhoto);
    if (input.roles & Cover)
        consider(0.45, Reason::Cover);
    if (input.roles & Face)
        consider(0.4, Reason::Face);
    return best;
}

std::optional<int> daysUntilOnThisDay(qint64 timestamp, const QDateTime &now, const QTimeZone &zone)
{
    return Scorer(now, zone).daysUntilOnThisDay(timestamp);
}

Score score(const Signals &input, const QDateTime &now, const QTimeZone &zone)
{
    return Scorer(now, zone)(input);
}

quint8 tier(double score)
{
    if (score <= 0)
        return 0;
    return quint8(std::min(double(tierCount - 1), std::max(1.0, std::ceil(score * (tierCount - 1)))));
}

} // namespace CacheImportance

CachePool cachePoolForBucket(int bucket)
{
    if (bucket <= 256)
        return CachePool::Thumbnails;
    if (bucket > 2048)
        return CachePool::Large;
    return CachePool::Screen;
}

CachePoolBudgets::CachePoolBudgets(qint64 limit)
{
    total = std::max<qint64>(0, limit);
    large = std::min(largeCap, total * 15 / 100);
    thumbnails = (total - large) / 2;
    screen = total - large - thumbnails;
}

qint64 CachePoolBudgets::operator[](CachePool pool) const
{
    switch (pool) {
    case CachePool::Thumbnails:
        return thumbnails;
    case CachePool::Screen:
        return screen;
    case CachePool::Large:
        return large;
    }
    return 0;
}

namespace CacheEviction {

namespace {
constexpr quint64 indexBits = 29;
constexpr quint64 indexMask = (quint64(1) << indexBits) - 1;

/// Tier (3 bits), last use in seconds since 2001 (32 bits), index (29 bits): one integer per file sorts fast.
quint64 sortKey(quint8 tier, qint64 lastUsed, int index)
{
    constexpr qint64 reference = 978'307'200; // 2001-01-01, as the Apple app
    const quint64 seconds = quint64(std::clamp<qint64>(lastUsed - reference, 0, qint64(UINT32_MAX)));
    return quint64(std::min<quint8>(tier, 7)) << 61 | seconds << indexBits | (quint64(index) & indexMask);
}
} // namespace

Plan plan(const std::vector<File> &files, const CachePoolBudgets &budgets)
{
    std::array<qint64, cachePoolCount> totals{};
    std::array<std::vector<quint64>, cachePoolCount> queues;
    for (int index = 0; index < int(files.size()); ++index) {
        const File &file = files[size_t(index)];
        if (file.isExempt)
            continue;
        const int pool = int(file.pool);
        totals[size_t(pool)] += file.size;
        if (!file.isKept)
            queues[size_t(pool)].push_back(sortKey(file.tier, file.lastUsed, index));
    }
    for (auto &queue : queues)
        std::sort(queue.begin(), queue.end());

    std::array<size_t, cachePoolCount> next{};
    Plan result;
    qint64 total = totals[0] + totals[1] + totals[2];
    const auto hasMore = [&](int pool) { return next[size_t(pool)] < queues[size_t(pool)].size(); };
    const auto remove = [&](int pool) {
        const int index = int(queues[size_t(pool)][next[size_t(pool)]++] & indexMask);
        result.removals.push_back(index);
        totals[size_t(pool)] -= files[size_t(index)].size;
        total -= files[size_t(index)].size;
    };
    const int large = int(CachePool::Large);
    while (totals[size_t(large)] > budgets.large && hasMore(large))
        remove(large);
    while (total > budgets.total) {
        int over = -1;
        qint64 overBy = 0;
        for (int pool = 0; pool < cachePoolCount; ++pool) {
            const qint64 by = totals[size_t(pool)] - budgets[CachePool(pool)];
            if (hasMore(pool) && by > 0 && (over < 0 || by > overBy)) {
                over = pool;
                overBy = by;
            }
        }
        if (over >= 0) {
            remove(over);
            continue;
        }
        // Every pool is within its share and the cache is still too large: the least important file of all goes.
        int least = -1;
        for (int pool = 0; pool < cachePoolCount; ++pool) {
            if (hasMore(pool) && (least < 0 || queues[size_t(pool)][next[size_t(pool)]] < queues[size_t(least)][next[size_t(least)]]))
                least = pool;
        }
        if (least < 0)
            break;
        remove(least);
    }
    result.remaining = total;
    return result;
}

} // namespace CacheEviction

namespace MemoryPressurePolicy {

std::vector<bool> survivors(const std::vector<Entry> &entries, Level level, qint64 limit, const QSet<qint64> &protectedIds,
                            const Focus &focus)
{
    std::vector<bool> result;
    result.reserve(entries.size());
    qint64 tileBytes = 0;
    const qint64 tileBudget = level == Level::Warning ? limit / 4 : limit / 10;
    for (const Entry &entry : entries) {
        const bool isTile = entry.decodedSize <= tileSize;
        if (focus.current && entry.fileId == *focus.current) {
            result.push_back(level == Level::Warning || entry.decodedSize <= 1024);
            continue;
        }
        if (focus.neighbours.contains(entry.fileId)) {
            result.push_back(level == Level::Warning ? entry.decodedSize <= 1024 : isTile);
            continue;
        }
        if (!isTile) {
            result.push_back(false);
            continue;
        }
        if (protectedIds.contains(entry.fileId)) {
            result.push_back(true);
            continue;
        }
        if (tileBytes + entry.cost > tileBudget) {
            result.push_back(false);
            continue;
        }
        tileBytes += entry.cost;
        result.push_back(true);
    }
    return result;
}

} // namespace MemoryPressurePolicy

qint64 defaultPreviewCacheLimit(qint64 freeBytes)
{
    constexpr qint64 mb = 1024 * 1024;
    if (freeBytes < 0)
        return 2048 * mb;
    return std::clamp<qint64>(freeBytes / 20, 512 * mb, 4096 * mb);
}

} // namespace ncp::domain
