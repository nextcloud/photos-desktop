// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// memory-perf: previews are decoded to the size a tile shows them at (SPEC §10: < 600 MB while scrolling 100 000
// items), not to the server bucket's. A 460 px tile of the 1024 bucket was a 1024 × 768 decode and texture (3 MB);
// filled to 460 px it is 613 × 460 (1.1 MB). The sizes are bucketed in steps of about a fifth, so tiles of one zoom
// level share their decodes and a window resize does not decode everything again; a larger decode that is at most half
// as large again is used as it is (cheap), a larger one is decoded again.

#pragma once

#include <QSize>

namespace ncp::domain::TileDecode {

/// A tile's size in device pixels, rounded up to the next step (64, 80, 96, 112, 128, 160, …, 1024, 1280, …).
int step(double devicePixels);
/// The size to decode a picture of `source` pixels to: `fill` (square tiles, cropped): its shorter side covers `side`;
/// otherwise (fitted) its longer side is `side`. Never larger than `source`, never longer than `maxLong` (the bucket).
QSize decodedSize(const QSize &source, int side, bool fill, int maxLong = 0);
/// The size to decode to so the picture covers a `box` (QML's `sourceSize` with PreserveAspectCrop); same limits.
QSize decodedSizeCovering(const QSize &source, const QSize &box, int maxLong = 0);
/// Whether a decode made for `cachedSide` serves a tile that wants `wantedSide` as it is (same mode).
bool reusable(int cachedSide, int wantedSide);

} // namespace ncp::domain::TileDecode
