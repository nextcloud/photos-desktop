// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Which photos stand for a group (Apple §16.8 living album covers; Apple §15.5, §16.8.2): favourites first, then what
// is known without looking at the picture. A living cover cross-fades between the album's chosen cover and a few of its
// key photos.
// Ported from photos-apple: PhotosDomain/KeyPhoto.swift; the cover choice from PhotosDomain/AlbumLooks.swift.

#pragma once

#include <QList>

#include <optional>
#include <vector>

namespace ncp::domain::AmbientKeyPhoto {

/// What the choice looks at; cheap to collect for 100 000 photos.
struct Traits
{
    bool isFavorite = false;
    bool isVideo = false;
    bool hasPreview = true;
    /// Width / height; 1 when unknown.
    double aspectRatio = 1;
    /// A PNG: more often a screenshot or a graphic than a photo.
    bool isPNG = false;
    /// An aesthetics score (−1 … 1) where one is known (none on the desktop yet: no own models, SPEC-2026-11-27 §9).
    std::optional<float> quality;
    /// A document, receipt or screenshot rather than a memorable photo.
    bool isUtility = false;
    /// The server made a BlurHash of it: its preview is known to exist.
    bool hasBlurhash = true;
};

/// Higher is a better key photo.
float score(const Traits &traits);
/// The index of the best-scored item in `[begin, end)`; ties go to the first (the newest).
std::optional<int> best(int begin, int end, const std::vector<float> &scores);
/// Up to `count` best-scored items of `[begin, end)`, in their order in the range. The key photo is first.
std::vector<int> highlights(int begin, int end, const std::vector<float> &scores, int count);

/// The photos a living album cover cross-fades between (Apple §16.8): the album's own cover first (when it is one of
/// `ids`), then the best of the rest, at most `count`, never a video. `ids` and `traits` are parallel.
QList<qint64> livingCover(const QList<qint64> &ids, const std::vector<Traits> &traits, std::optional<qint64> cover, int count = 4);

} // namespace ncp::domain::AmbientKeyPhoto
