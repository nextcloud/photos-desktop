// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosDomain/KeyPhoto.swift.

#include "AmbientKeyPhoto.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace ncp::domain::AmbientKeyPhoto {

float score(const Traits &traits)
{
    float result = 0;
    // Nothing to show is never the key photo while there is something else.
    if (!traits.hasPreview)
        result -= 10;
    if (traits.isFavorite)
        result += 2;
    if (traits.quality && std::isfinite(*traits.quality))
        result += std::max(std::min(*traits.quality, 1.0f), -1.0f);
    if (traits.isUtility)
        result -= 1.5f;
    if (!traits.hasBlurhash)
        result -= 0.5f;
    if (traits.isVideo)
        result -= 0.3f;
    if (traits.isPNG)
        result -= 0.4f;
    // Panoramas and phone-screen shapes look poor in a card.
    const double ratio = std::isfinite(traits.aspectRatio) && traits.aspectRatio > 0 ? traits.aspectRatio : 1;
    if (ratio > 2.2 || ratio < 0.5)
        result -= 0.3f;
    return result;
}

std::optional<int> best(int begin, int end, const std::vector<float> &scores)
{
    std::optional<int> result;
    float bestScore = -std::numeric_limits<float>::infinity();
    for (int i = std::max(0, begin); i < end && i < int(scores.size()); ++i) {
        if (scores[size_t(i)] > bestScore) {
            result = i;
            bestScore = scores[size_t(i)];
        }
    }
    return result;
}

std::vector<int> highlights(int begin, int end, const std::vector<float> &scores, int count)
{
    if (count <= 0 || begin >= end)
        return {};
    const int low = std::max(0, begin);
    const int high = std::min(end, int(scores.size()));
    if (low >= high)
        return {};
    if (high - low <= count) {
        const auto key = best(low, high, scores);
        if (!key)
            return {};
        std::vector<int> result{*key};
        for (int i = low; i < high; ++i) {
            if (i != *key)
                result.push_back(i);
        }
        return result;
    }
    // Keep the `count` best seen so far, best first; equal scores keep their order (the first wins).
    std::vector<std::pair<int, float>> kept;
    kept.reserve(size_t(count) + 1);
    for (int i = low; i < high; ++i) {
        const float s = scores[size_t(i)];
        if (int(kept.size()) == count && kept.back().second >= s)
            continue;
        auto position = std::find_if(kept.begin(), kept.end(), [s](const auto &entry) { return entry.second < s; });
        kept.insert(position, {i, s});
        if (int(kept.size()) > count)
            kept.pop_back();
    }
    std::vector<int> rest;
    for (size_t i = 1; i < kept.size(); ++i)
        rest.push_back(kept[i].first);
    std::sort(rest.begin(), rest.end());
    std::vector<int> result{kept.front().first};
    result.insert(result.end(), rest.begin(), rest.end());
    return result;
}

QList<qint64> livingCover(const QList<qint64> &ids, const std::vector<Traits> &traits, std::optional<qint64> cover, int count)
{
    QList<qint64> result;
    if (count <= 0 || ids.isEmpty() || traits.size() != size_t(ids.size()))
        return result;
    std::vector<float> scores;
    scores.reserve(traits.size());
    for (const auto &t : traits)
        scores.push_back(t.isVideo ? -std::numeric_limits<float>::infinity() : score(t));
    if (cover && ids.contains(*cover))
        result.append(*cover);
    for (const int index : highlights(0, int(ids.size()), scores, count + 1)) {
        if (int(result.size()) >= count)
            break;
        const qint64 id = ids[index];
        if (!std::isfinite(scores[size_t(index)]) || result.contains(id))
            continue;
        result.append(id);
    }
    return result;
}

} // namespace ncp::domain::AmbientKeyPhoto
