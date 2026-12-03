// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Which segmented subjects become a sticker, and which photos make a person's sticker pack (Apple §15.8.2, Apple
// §15.8.2). Pure, so it is unit-tested; the segmentation itself is the platform's (Windows AI where available) and the
// desktop's manual lasso otherwise.
// Ported from photos-apple: PhotosDomain/StickerSubjects.swift.

#pragma once

#include "model/Model.h"

#include <QHash>
#include <QList>
#include <QPointF>
#include <QRectF>

#include <optional>
#include <vector>

namespace ncp::domain {

/// One subject a segmentation found in a photo (a person, a pet, an object in front).
struct StickerSubject
{
    /// The instance's number in the segmentation result.
    int instance = 0;
    /// Its bounding box in the picture's unit coordinates (origin top left).
    QRectF box;
    /// The share of the picture's pixels it covers (0…1).
    double coverage = 0;
};

namespace StickerSubjects {
/// Subjects smaller than this share of the picture are specks in the background, not what the photo is of.
constexpr double minimumCoverage = 0.01;
/// How many stickers a person's pack has at most.
constexpr int packSize = 8;
/// A face smaller than this (share of the picture's width) gives a sticker of a crowd, not of the person.
constexpr double minimumFaceWidth = 0.06;

/// The subjects to lift. With a face: the subject that contains the face's centre, else the one that overlaps the face
/// most; none when no subject touches it. Without: every subject that is not a speck; the largest when all are small.
QList<int> choose(const std::vector<StickerSubject> &subjects, const std::optional<QRectF> &face = std::nullopt);
/// The photos for a person's sticker pack: those where the face is large enough, favourites first, the rest spread
/// over time; at most `count`, larger faces first.
QList<qint64> packPhotos(const std::vector<MediaItem> &items, const QHash<qint64, QRectF> &faces, int count = packSize);
/// create-finish: where no segmentation is available, the outline a person's sticker starts from — head (with room for
/// hair) and shoulders around a face box — as a lasso in the picture's unit coordinates (origin top left), clipped to
/// the picture. `aspect` is the picture's width / height, so the head stays round in portrait and landscape photos.
/// The user adjusts it with the manual cut-out's lasso and brush.
QList<QPointF> portraitOutline(const QRectF &face, double aspect);
} // namespace StickerSubjects

} // namespace ncp::domain
