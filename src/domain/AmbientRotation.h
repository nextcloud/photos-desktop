// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// How photos take turns on the desktop, the lock screen, in the photo frame and on living album covers (SPEC-2026-11-27
// §8.8, §16.8; Apple §15.4): a fixed order per source (in order, or shuffled with a seed from the source), every photo
// once before any comes again, time slots counted from 1970 so a restart continues where it was. Also which part of a
// photo fills a screen. Ported from photos-apple: PhotosCore/Ambient/AmbientRotation.swift.

#pragma once

#include <QRect>
#include <QSize>
#include <QString>

#include <optional>
#include <vector>

namespace ncp::domain::AmbientRotation {

/// A seed from a text (FNV-1a 64): the same for the same text in every process.
quint64 seed(const QString &text);
/// The indices `0..<count` in an order that only depends on `seed` (Fisher–Yates with SplitMix64).
std::vector<int> shuffledOrder(int count, quint64 seed);
/// The number of the time slot `unixSeconds` is in: slots are `interval` seconds long and counted from 1970.
qint64 slot(double unixSeconds, double interval);
/// When a slot starts (Unix seconds).
double startOfSlot(qint64 slot, double interval);
/// The photo (an index into the source's list) for a slot; shuffled with `seed` when given.
std::optional<int> index(qint64 slot, int count, std::optional<quint64> seed);

enum class Orientation { Landscape, Portrait, Square };
Orientation orientation(int width, int height);
/// A photo of orientation `photo` fills a screen of orientation `screen` without losing most of it.
bool fits(Orientation photo, Orientation screen);
/// The position (into `order`) of the next photo from `position` on that suits a screen: the first one of the screen's
/// orientation, or `position` itself when none does. Nothing for an empty order.
std::optional<int> next(int position, const std::vector<int> &order, const std::vector<Orientation> &orientations,
                        Orientation screen);

/// The part of an image of `image` size that fills `target` (centred, cropping what does not fit: "Fill screen").
QRect fillCrop(QSize image, QSize target);

} // namespace ncp::domain::AmbientRotation
