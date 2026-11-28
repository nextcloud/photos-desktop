// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosDomain/StickerSubjects.swift.

#include "StickerSubjects.h"

#include "CollageLayout.h"

#include <QSet>

#include <algorithm>

namespace ncp::domain::StickerSubjects {

namespace {
double area(const QRectF &rect)
{
    return rect.isEmpty() ? 0 : rect.width() * rect.height();
}
} // namespace

QList<int> choose(const std::vector<StickerSubject> &subjects, const std::optional<QRectF> &face)
{
    if (subjects.empty())
        return {};
    if (face) {
        const QPointF centre = face->center();
        const StickerSubject *holder = nullptr;
        for (const auto &subject : subjects) {
            if (subject.box.contains(centre) && (!holder || subject.coverage > holder->coverage))
                holder = &subject;
        }
        if (holder)
            return {holder->instance};
        const StickerSubject *best = nullptr;
        double bestOverlap = 0;
        for (const auto &subject : subjects) {
            const double overlap = area(subject.box.intersected(*face));
            if (overlap > 0 && overlap > bestOverlap) {
                best = &subject;
                bestOverlap = overlap;
            }
        }
        return best ? QList<int>{best->instance} : QList<int>{};
    }
    QList<int> visible;
    for (const auto &subject : subjects) {
        if (subject.coverage >= minimumCoverage)
            visible.append(subject.instance);
    }
    if (!visible.isEmpty()) {
        std::sort(visible.begin(), visible.end());
        return visible;
    }
    const auto largest = std::max_element(subjects.begin(), subjects.end(),
                                          [](const StickerSubject &a, const StickerSubject &b) { return a.coverage < b.coverage; });
    return {largest->instance};
}

QList<qint64> packPhotos(const std::vector<MediaItem> &items, const QHash<qint64, QRectF> &faces, int count)
{
    std::vector<MediaItem> usable;
    for (const auto &item : items) {
        if (item.kind != MediaKind::Image || item.isLivePhotoVideo || item.isArchived)
            continue;
        if (faces.value(item.fileId).width() >= minimumFaceWidth)
            usable.push_back(item);
    }
    std::stable_sort(usable.begin(), usable.end(), [](const MediaItem &a, const MediaItem &b) { return a.timestamp() < b.timestamp(); });
    if (count <= 0 || usable.empty())
        return {};
    std::vector<MediaItem> favorites;
    for (const auto &item : usable) {
        if (item.isFavorite)
            favorites.push_back(item);
    }
    auto chosen = CollagePicker::spread(favorites, std::min(int(favorites.size()), count / 2));
    QSet<qint64> taken;
    for (const auto &item : chosen)
        taken.insert(item.fileId);
    std::vector<MediaItem> rest;
    for (const auto &item : usable) {
        if (!taken.contains(item.fileId))
            rest.push_back(item);
    }
    const auto more = CollagePicker::spread(rest, count - int(chosen.size()));
    chosen.insert(chosen.end(), more.begin(), more.end());
    // Larger faces first: they make the clearest stickers.
    std::stable_sort(chosen.begin(), chosen.end(), [&](const MediaItem &a, const MediaItem &b) {
        return faces.value(a.fileId).width() > faces.value(b.fileId).width();
    });
    QList<qint64> result;
    for (const auto &item : chosen)
        result.append(item.fileId);
    return result;
}

} // namespace ncp::domain::StickerSubjects
