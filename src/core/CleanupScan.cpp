// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "CleanupScan.h"

#include "store/IndexQueries.h"

#include <algorithm>

namespace ncp::core::CleanupScan {

Result scan(store::AccountStore &store, int maxListed)
{
    Result result;
    QList<std::pair<FileId, qint64>> freeable;

    // 1. Duplicates: only items that share size, capture second and pixel size with another (Apple's query).
    const auto duplicateItems = store.items(store::IndexQueries::duplicateCandidateIds(store.db()));
    QHash<FileId, const MediaItem *> byId;
    for (const auto &item : duplicateItems)
        byId.insert(item.fileId, &item);
    for (const auto &group : domain::Duplicates::groups(duplicateItems)) {
        std::vector<MediaItem> copies;
        for (const FileId id : group.items) {
            if (const auto *item = byId.value(id))
                copies.push_back(*item);
        }
        const auto keeper = domain::Duplicates::keeper(copies);
        if (copies.size() < 2 || !keeper)
            continue;
        DuplicateGroup listed{group.id, group.wastedBytes, {}};
        bool anyDeletable = false;
        for (const auto &copy : copies) {
            const bool keep = copy.fileId == keeper->fileId;
            if (!keep && copy.permissions.canDelete()) {
                anyDeletable = true;
                freeable.append({copy.fileId, copy.size});
                result.duplicateBytes += double(copy.size);
                ++result.duplicateCopies;
            }
            listed.copies.push_back({copy, keep, keeper->reason});
        }
        if (anyDeletable && int(result.duplicates.size()) < maxListed)
            result.duplicates.push_back(std::move(listed));
    }

    // 2. and 3. Free up space: videos, PNGs and images named like screenshots; the rules decide (Apple's query).
    const auto candidateIds =
        store::IndexQueries::freeUpCandidateIds(store.db(), domain::Cleanup::screenshotLikePatterns());
    for (const auto &candidates : domain::Cleanup::candidates(store.items(candidateIds))) {
        const bool videos = candidates.category == domain::Cleanup::Category::LargeVideos;
        auto &list = videos ? result.largeVideos : result.screenshots;
        double &bytes = videos ? result.largeVideoBytes : result.screenshotBytes;
        for (const auto &item : candidates.items) {
            if (int(list.size()) < maxListed)
                list.push_back(item);
            bytes += double(item.size);
            freeable.append({item.fileId, item.size});
        }
    }
    // Screenshots and recordings together, largest first.
    std::stable_sort(result.screenshots.begin(), result.screenshots.end(),
                     [](const MediaItem &a, const MediaItem &b) { return a.size > b.size; });
    result.totalBytes = double(domain::cleanUpBytes(freeable));
    return result;
}

} // namespace ncp::core::CleanupScan
