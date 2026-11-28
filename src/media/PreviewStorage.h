// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// How previews are kept on disk (SPEC §4.6): as WebP (quality 80), the role HEIC plays in the Apple app (Apple
// §18.3.3) — smaller files that decode fast on every platform. Needs Qt's WebP image plugin (qtimageformats); without
// it, or when WebP would not be smaller, the server's bytes are kept as they came.

#pragma once

#include <QByteArray>
#include <QImage>

namespace ncp::media::PreviewStorage {

inline constexpr int webpQuality = 80;

/// Whether Qt can write WebP here.
bool canEncodeWebP();
/// The bytes to store for a server preview: WebP when that is available and smaller, else `data` unchanged.
QByteArray encodeForDisk(const QByteArray &data);
/// The bytes to store for a thumbnail made locally (from an original): WebP, else JPEG.
QByteArray encodeImage(const QImage &image);

} // namespace ncp::media::PreviewStorage
