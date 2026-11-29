// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosDomain/SmartOfflinePolicy.swift.

#include "SmartOffline.h"

#include <QHash>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace ncp::domain::SmartOffline {

qint64 bytes(Budget budget)
{
    switch (budget) {
    case Budget::Off:
        return 0;
    case Budget::Small:
        return 1'000'000'000;
    case Budget::Medium:
        return 5'000'000'000;
    case Budget::Large:
        return 20'000'000'000;
    }
    return 0;
}

QString toString(Budget budget)
{
    switch (budget) {
    case Budget::Off:
        return u"off"_s;
    case Budget::Small:
        return u"small"_s;
    case Budget::Medium:
        return u"medium"_s;
    case Budget::Large:
        return u"large"_s;
    }
    return u"small"_s;
}

Budget budgetFromString(const QString &text)
{
    for (const Budget budget : {Budget::Off, Budget::Small, Budget::Medium, Budget::Large}) {
        if (toString(budget) == text)
            return budget;
    }
    return defaultBudget;
}

QString toString(Quality quality)
{
    return quality == Quality::Original ? u"original"_s : u"screen"_s;
}

Quality qualityFromString(const QString &text)
{
    return text == u"original" ? Quality::Original : Quality::Screen;
}

static const std::pair<Reason, const char16_t *> reasonNames[] = {
    {Reason::None, u"none"},        {Reason::OnThisDay, u"onThisDay"}, {Reason::Favorite, u"favorite"},
    {Reason::Recent, u"recent"},    {Reason::Album, u"album"},         {Reason::Viewed, u"viewed"},
    {Reason::MemoryCover, u"memoryCover"}, {Reason::KeyPhoto, u"keyPhoto"}, {Reason::Cover, u"cover"},
    {Reason::Face, u"face"},
};

QString toString(Reason reason)
{
    for (const auto &[r, name] : reasonNames) {
        if (r == reason)
            return QString::fromUtf16(name);
    }
    return u"none"_s;
}

Reason reasonFromString(const QString &text)
{
    for (const auto &[r, name] : reasonNames) {
        if (text == QStringView(name))
            return r;
    }
    return Reason::None;
}

std::vector<Ranked> rank(const std::vector<Candidate> &candidates, const CacheImportance::Scorer &scorer)
{
    std::vector<Ranked> result;
    result.reserve(candidates.size());
    for (const auto &candidate : candidates) {
        const auto scored = scorer(candidate.importance);
        if (scored.reason != Reason::None && scored.score > 0)
            result.push_back({candidate, scored.score, scored.reason});
    }
    std::sort(result.begin(), result.end(), [](const Ranked &a, const Ranked &b) {
        if (a.score != b.score)
            return a.score > b.score;
        const qint64 ta = a.candidate.importance.timestamp.value_or(0);
        const qint64 tb = b.candidate.importance.timestamp.value_or(0);
        if (ta != tb)
            return ta > tb;
        return a.candidate.fileId > b.candidate.fileId;
    });
    return result;
}

Quality quality(bool isVideo, Quality chosen)
{
    return isVideo ? Quality::Screen : chosen;
}

qint64 estimatedBytes(const Candidate &candidate, Quality chosen, qint64 previewBytes)
{
    if (quality(candidate.isVideo, chosen) == Quality::Screen)
        return previewBytes;
    return candidate.size > 0 ? candidate.size : defaultOriginalBytes;
}

Plan plan(const std::vector<Ranked> &ranked, const std::vector<Kept> &kept, const QHash<qint64, QString> &present,
          qint64 budget, Quality chosen, qint64 previewBytes)
{
    QHash<qint64, const Kept *> keptById;
    for (const auto &file : kept)
        keptById.insert(file.fileId, &file);
    QHash<qint64, const Ranked *> candidates;
    for (const auto &entry : ranked)
        candidates.insert(entry.candidate.fileId, &entry);
    // A kept file is still good when the library shows its photo with the same ETag and, for a candidate, it has the
    // quality asked for (one that is no candidate any more just waits for its room to be needed).
    const auto isCurrent = [&](const Kept &file) {
        if (const auto *entry = candidates.value(file.fileId))
            return entry->candidate.etag == file.etag && file.quality == quality(entry->candidate.isVideo, chosen);
        const auto it = present.constFind(file.fileId);
        return it != present.cend() && *it == file.etag;
    };
    Plan result;
    if (budget > 0) {
        for (const auto &entry : ranked) {
            const Kept *current = keptById.value(entry.candidate.fileId);
            if (current && !isCurrent(*current))
                current = nullptr;
            const qint64 cost = current ? current->bytes : estimatedBytes(entry.candidate, chosen, std::max<qint64>(1, previewBytes));
            // Smaller ones further down may still fit (originals differ in size).
            if (result.wantedBytes + cost > budget)
                continue;
            result.wanted.insert(entry.candidate.fileId);
            result.wantedBytes += cost;
            if (!current)
                result.downloads.push_back(entry);
        }
    }
    // Stale files go in any case; then, as long as the kept files and the downloads would not fit, the least recently
    // used of those that are not wanted any more.
    std::vector<const Kept *> unwanted;
    for (const auto &file : kept) {
        if (!isCurrent(file))
            result.evictions.push_back(file.fileId);
        else if (!result.wanted.contains(file.fileId))
            unwanted.push_back(&file);
    }
    qint64 total = result.wantedBytes;
    for (const auto *file : unwanted)
        total += file->bytes;
    std::sort(unwanted.begin(), unwanted.end(), [](const Kept *a, const Kept *b) {
        return a->lastUsed != b->lastUsed ? a->lastUsed < b->lastUsed : a->fileId < b->fileId;
    });
    for (const auto *file : unwanted) {
        if (total <= budget)
            break;
        result.evictions.push_back(file->fileId);
        total -= file->bytes;
    }
    return result;
}

bool mayDownload(bool isConnected, bool isMetered, bool isPowerSaving)
{
    return isConnected && !isMetered && !isPowerSaving;
}

} // namespace ncp::domain::SmartOffline
