// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Clean up (SPEC §7.21, Apple §19.3; Apple §7.15, §19.3): exact duplicates (same size, capture second and pixel size)
// with the copy suggested to keep, and the "free up space" candidates — screenshots, screen recordings, videos over 100
// MiB. Conservative, because everything offered is deleted on the server. Pure. Ported from photos-apple:
// PhotosDomain/Cleanup.swift, PhotosDomain/Stacks.swift (Duplicates), PhotosDomain/SimilarShots.swift (CleanUpTotals).

#pragma once

#include "model/Model.h"

#include <QList>
#include <QString>

#include <optional>
#include <vector>

namespace ncp::domain {

namespace Cleanup {

/// Videos above this size are suggested (100 MiB).
inline constexpr qint64 largeVideoSize = qint64(100) * 1024 * 1024;

enum class Category { Screenshots, ScreenRecordings, LargeVideos };

struct Candidates
{
    Category category;
    /// Largest first.
    std::vector<MediaItem> items;
    qint64 totalBytes() const;
};

bool isPhoneScreenSize(int width, int height);
/// An image named like a screenshot, or a PNG with exactly a phone screen's size and no location.
bool isScreenshot(const MediaItem &item);
bool isScreenRecording(const MediaItem &item);
bool isLargeVideo(const MediaItem &item, qint64 threshold = largeVideoSize);
/// Each item is in one category at most (a screen recording is not listed again among the large videos).
std::optional<Category> category(const MediaItem &item, qint64 threshold = largeVideoSize);
/// Non-empty categories in a fixed order; items the user may not delete, Live Photo videos and archived items are
/// left out.
std::vector<Candidates> candidates(const std::vector<MediaItem> &items, qint64 threshold = largeVideoSize);
/// SQL `LIKE` patterns wider than the screenshot names (for the store query that narrows the index down).
QStringList screenshotLikePatterns();

} // namespace Cleanup

namespace Duplicates {

struct Group
{
    QString id;
    /// Sorted by path.
    QList<FileId> items;
    /// The bytes of all copies but one.
    qint64 wastedBytes = 0;
};

/// Exact copies: same size, capture second and width × height; groups of two or more, most wasted bytes first.
std::vector<Group> groups(const std::vector<MediaItem> &items);

enum class KeepReason { Favorite, OwnFile, Oldest, FirstByPath };
struct Keeper
{
    FileId fileId = 0;
    KeepReason reason = KeepReason::FirstByPath;
};
/// The copy suggested to keep: the only favourite, else the user's own file, else the one on the server the longest,
/// else the first by path.
std::optional<Keeper> keeper(const std::vector<MediaItem> &copies);

} // namespace Duplicates

/// Bytes freed by deleting all these files, each counted once (a large video can also be a duplicate copy).
qint64 cleanUpBytes(const QList<std::pair<FileId, qint64>> &files);

} // namespace ncp::domain
