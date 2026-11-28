// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The importance-aware cache (SPEC §4.6, Apple §18.2): how much a photo matters for what this computer keeps of it,
// how the preview cache's limit is shared between sizes, which files go when it is over its limit, and what the
// decoded previews in memory give back under memory pressure. Pure and deterministic, so all of it is unit-tested.
// Ported from photos-apple: PhotosDomain/CacheImportance.swift, PhotosDomain/CacheEviction.swift.

#pragma once

#include <QDateTime>
#include <QSet>
#include <QTimeZone>

#include <cstdint>
#include <optional>
#include <vector>

namespace ncp::domain {

/// One score per photo (0…1), the best of its reasons (Apple §18.2.2):
/// - On this day in the next 7 days: 1.0 − 0.01 per day away
/// - Recent (last 12 months): 0.9, halving every 60 days
/// - Viewed (last 90 days): 0.7, halving every 14 days; +0.025 per further view (≤ +0.1)
/// - Memory cover: 0.65 · Album opened (last 30 days): 0.6, halving every 7 days · Key photo: 0.5
/// - Cover of an album, place or tag: 0.45 · Face (a person's cover): 0.4 · Favourite: 0.35–0.55, newer higher
namespace CacheImportance {

inline constexpr int recentMonths = 12;
inline constexpr double recentHalfLife = 60;
inline constexpr int upcomingDays = 7;
inline constexpr double albumWindowDays = 30;
inline constexpr double viewedWindowDays = 90;
inline constexpr double viewedHalfLife = 14;
inline constexpr int tierCount = 5;

enum class Reason { None, OnThisDay, Favorite, Recent, Album, Viewed, MemoryCover, KeyPhoto, Cover, Face };

/// Where else a photo is shown apart from the grids (bit set, stored in `cacheRole.roles`).
enum Role : int { Cover = 1, KeyPhoto = 2, MemoryCover = 4, Face = 8 };

struct Signals
{
    /// When it was taken (Unix seconds; nullopt: unknown).
    std::optional<qint64> timestamp;
    bool isFavorite = false;
    /// When an album that contains it was last opened (Unix seconds).
    std::optional<qint64> albumViewedAt;
    /// When it was last looked at in the viewer, and how often.
    std::optional<qint64> viewedAt;
    int viewCount = 0;
    int roles = 0;
};

struct Score
{
    double score = 0;
    Reason reason = Reason::None;
};

/// Scores many photos for one moment: the calendar work is done once (100 000 photos in a few milliseconds). Dates are
/// taken in `zone` at its current UTC offset.
class Scorer
{
public:
    Scorer(const QDateTime &now, const QTimeZone &zone = QTimeZone::systemTimeZone());
    Score operator()(const Signals &input) const;
    std::optional<int> daysUntilOnThisDay(qint64 timestamp) const;

private:
    qint64 m_now = 0;
    qint64 m_recentStart = 0;
    int m_offset = 0;
    int m_year = 0;
    /// month * 100 + day of today and the next days, and their years.
    int m_upcoming[upcomingDays] = {};
    int m_upcomingYear[upcomingDays] = {};
};

/// The score and reason of a photo (score 0, Reason::None when nothing applies). Calendar days in `zone`.
Score score(const Signals &input, const QDateTime &now, const QTimeZone &zone = QTimeZone::systemTimeZone());
/// In how many days (0 = today … upcomingDays − 1) the photo's month and day come round in a later year.
std::optional<int> daysUntilOnThisDay(qint64 timestamp, const QDateTime &now, const QTimeZone &zone = QTimeZone::systemTimeZone());
/// 0 for no reason; 1…4 for the quarters of the score. Lower tiers are evicted first.
quint8 tier(double score);

} // namespace CacheImportance

/// The parts of the preview cache that sizes compete in: a 4096 px preview takes the room of a hundred thumbnails.
enum class CachePool { Thumbnails = 0, Screen = 1, Large = 2 };
inline constexpr int cachePoolCount = 3;
CachePool cachePoolForBucket(int bucket);

/// How the limit is shared: large previews 15 % (at most 300 MB, a hard cap); thumbnails and screen previews half and
/// half of the rest, each may use room the other leaves free.
struct CachePoolBudgets
{
    static constexpr qint64 largeCap = qint64(300) * 1024 * 1024;
    qint64 total = 0;
    qint64 thumbnails = 0;
    qint64 screen = 0;
    qint64 large = 0;

    explicit CachePoolBudgets(qint64 total);
    qint64 operator[](CachePool pool) const;
};

namespace CacheEviction {

struct File
{
    qint64 size = 0;
    /// Last use (the file's modification time), Unix seconds.
    qint64 lastUsed = 0;
    CachePool pool = CachePool::Thumbnails;
    /// CacheImportance::tier of its photo: lower goes first.
    quint8 tier = 0;
    /// Never removed, but counted (pinned previews).
    bool isKept = false;
    /// Never removed and not counted.
    bool isExempt = false;
};

struct Plan
{
    /// Indexes into the files, in the order they go.
    std::vector<int> removals;
    /// Bytes that count towards the limit after the removals.
    qint64 remaining = 0;
};

/// 1. Large previews above their cap go, whatever the total. 2. While the total is over the limit, the pool furthest
/// over its share gives one file; when no pool is over its share, the least important file of any pool goes. Within a
/// pool the lowest tier goes first, the least recently used among equals.
Plan plan(const std::vector<File> &files, const CachePoolBudgets &budgets);

} // namespace CacheEviction

/// What the decoded previews in memory give back under memory pressure (Apple §18.2.4): what is on screen stays.
namespace MemoryPressurePolicy {

enum class Level { Warning, Critical };
/// Decodes up to this long edge are grid tiles and covers.
inline constexpr int tileSize = 512;

struct Entry
{
    qint64 fileId = 0;
    int decodedSize = 0;
    qint64 cost = 0;
};

struct Focus
{
    std::optional<qint64> current;
    QSet<qint64> neighbours;
};

/// For each entry (most recently used first), whether it stays.
std::vector<bool> survivors(const std::vector<Entry> &entries, Level level, qint64 limit, const QSet<qint64> &protectedIds,
                            const Focus &focus);

} // namespace MemoryPressurePolicy

/// The default preview-cache limit (Apple §18.2.3 for a desktop, SPEC §4.6): a twentieth of the free space, at least
/// 512 MB, at most 4 GB; 2 GB when the free space is unknown (negative). The setting ranges 500 MB – 100 GB.
qint64 defaultPreviewCacheLimit(qint64 freeBytes);
inline constexpr qint64 previewCacheLimitMin = qint64(500) * 1024 * 1024;
inline constexpr qint64 previewCacheLimitMax = qint64(100) * 1024 * 1024 * 1024;

} // namespace ncp::domain
