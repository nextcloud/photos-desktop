// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosDomain/StickerSubjects.swift.

#include "StickerSubjects.h"

#include "CollageLayout.h"

#include <QSet>

#include <algorithm>
#include <cmath>
#include <numbers>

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

QList<QPointF> portraitOutline(const QRectF &face, double aspect)
{
    if (face.isEmpty() || aspect <= 0)
        return {};
    // Worked out with the picture `aspect` units wide and 1 high, so the proportions are those of the photo.
    const double x0 = face.x() * aspect;
    const double y0 = face.y();
    const double fw = face.width() * aspect;
    const double fh = face.height();
    const double cx = x0 + fw / 2;
    // The head: an ellipse a little wider than the face and reaching above it for the hair.
    const double cy = y0 + fh * 0.42;
    const double rx = fw * 0.8;
    const double ry = fh * 0.98;
    QList<QPointF> points;
    // From the right side below the middle, over the top, to the left side (y grows downwards).
    constexpr int steps = 28;
    for (int i = 0; i <= steps; ++i) {
        const double degrees = -30.0 + 240.0 * i / steps;
        const double angle = degrees * std::numbers::pi / 180.0;
        points << QPointF(cx + rx * std::cos(angle), cy - ry * std::sin(angle));
    }
    // Neck, shoulders and the chest down to the frame of a portrait.
    const double neck = y0 + fh * 1.2;
    const double shoulder = y0 + fh * 1.75;
    const double bottom = y0 + fh * 2.9;
    points << QPointF(cx - fw * 0.42, neck) << QPointF(cx - fw * 1.55, shoulder) << QPointF(cx - fw * 1.75, bottom)
           << QPointF(cx + fw * 1.75, bottom) << QPointF(cx + fw * 1.55, shoulder) << QPointF(cx + fw * 0.42, neck);
    QList<QPointF> unit;
    for (const auto &p : std::as_const(points))
        unit << QPointF(std::clamp(p.x() / aspect, 0.0, 1.0), std::clamp(p.y(), 0.0, 1.0));
    return unit;
}

} // namespace ncp::domain::StickerSubjects
