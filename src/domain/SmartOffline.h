// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// memory-perf: smart offline (SPEC §7.19, Apple §15.8.1): which photos are worth having on this computer without a
// connection, within a storage budget, and which go when room is needed. Every candidate is scored by CacheImportance
// (Apple §18.2), the ranking the preview cache evicts by: On this day, recent, viewed, memory covers, albums opened, key
// photos, covers, faces, favourites. The wanted set is the best-scored candidates whose sizes add up to the budget;
// files that are kept but no longer wanted stay until their room is needed, then the least recently used go first.
// Downloads only on an unmetered network and not in a power-saving mode; removing never waits. Pure, unit-tested.
// Ported from photos-apple: PhotosDomain/SmartOfflinePolicy.swift.

#pragma once

#include "CacheImportance.h"

#include <QSet>
#include <QString>

#include <vector>

namespace ncp::domain::SmartOffline {

/// Settings › Storage › Smart offline: how much room it may take (decimal gigabytes, as the system counts). Per
/// computer, the same for all accounts; Small by default (Apple's decision).
enum class Budget { Off, Small, Medium, Large };
inline constexpr Budget defaultBudget = Budget::Small;
qint64 bytes(Budget budget);
QString toString(Budget budget);
Budget budgetFromString(const QString &text);

/// What is kept of a photo: a preview as large as a screen shows it, or the original.
enum class Quality { Screen, Original };
QString toString(Quality quality);
Quality qualityFromString(const QString &text);

/// Long edge of a kept preview.
inline constexpr int previewSize = 2048;
/// What a preview is assumed to take before real ones were measured; originals of unknown size.
inline constexpr qint64 defaultPreviewBytes = 450'000;
inline constexpr qint64 defaultOriginalBytes = 3'000'000;

using Reason = CacheImportance::Reason;
QString toString(Reason reason);
Reason reasonFromString(const QString &text);

/// A photo smart offline could keep, as the index knows it.
struct Candidate
{
    qint64 fileId = 0;
    QString etag;
    bool isVideo = false;
    /// Size of the original (0: unknown).
    qint64 size = 0;
    CacheImportance::Signals importance;
};

struct Ranked
{
    Candidate candidate;
    double score = 0;
    Reason reason = Reason::None;
};

/// A file smart offline has on this computer.
struct Kept
{
    qint64 fileId = 0;
    QString etag;
    qint64 bytes = 0;
    /// When it was last shown (or downloaded), Unix seconds.
    qint64 lastUsed = 0;
    Quality quality = Quality::Screen;
};

struct Plan
{
    /// Best first.
    std::vector<Ranked> downloads;
    /// Stale files first (gone, archived, changed, other quality), then the least recently used unwanted ones.
    std::vector<qint64> evictions;
    QSet<qint64> wanted;
    qint64 wantedBytes = 0;
};

/// Candidates with a reason, best first; ties: newer first, then the higher file id.
std::vector<Ranked> rank(const std::vector<Candidate> &candidates, const CacheImportance::Scorer &scorer);
/// Videos are always kept as previews (one video takes the room of hundreds of photos).
Quality quality(bool isVideo, Quality chosen);
qint64 estimatedBytes(const Candidate &candidate, Quality chosen, qint64 previewBytes = defaultPreviewBytes);
/// The pass. `present`: the ETags of kept photos the library still shows (a kept file missing there goes at once).
Plan plan(const std::vector<Ranked> &ranked, const std::vector<Kept> &kept, const QHash<qint64, QString> &present,
          qint64 budget, Quality chosen, qint64 previewBytes = defaultPreviewBytes);

/// Whether a pass may download now: connected, not metered (cellular, a hotspot, a connection marked metered), not in a
/// power-saving mode. Removing files never waits for this.
bool mayDownload(bool isConnected, bool isMetered, bool isPowerSaving);

} // namespace ncp::domain::SmartOffline
