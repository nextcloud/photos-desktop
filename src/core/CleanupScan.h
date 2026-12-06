// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// What Utilities › Clean up shows (SPEC §7.21, Apple §19.3), read from the index with narrow queries: exact duplicates
// with the copy suggested to keep, large videos, screenshots and screen recordings, and how much can be freed. For a
// worker thread with a reader connection; the view model only turns the result into rows.

#pragma once

#include "domain/Cleanup.h"
#include "store/AccountStore.h"

#include <vector>

namespace ncp::core::CleanupScan {

struct Copy
{
    MediaItem item;
    /// The copy suggested to keep, and why.
    bool keep = false;
    domain::Duplicates::KeepReason reason = domain::Duplicates::KeepReason::FirstByPath;
};

struct DuplicateGroup
{
    QString id;
    qint64 wastedBytes = 0;
    std::vector<Copy> copies;
};

struct Result
{
    /// Groups with at least one copy that may be deleted, in the order of `domain::Duplicates::groups` (most wasted
    /// first); at most `maxListed`.
    std::vector<DuplicateGroup> duplicates;
    /// At most `maxListed` each (the totals count all).
    std::vector<MediaItem> largeVideos;
    /// Screenshots and screen recordings together, largest first.
    std::vector<MediaItem> screenshots;
    double duplicateBytes = 0;
    int duplicateCopies = 0;
    double largeVideoBytes = 0;
    double screenshotBytes = 0;
    /// "Up to X can be freed": every file counted once.
    double totalBytes = 0;
};

/// Throws `store::SqlError`.
Result scan(store::AccountStore &store, int maxListed);

} // namespace ncp::core::CleanupScan
