// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Image decoding (SPEC §4.6): Qt's image readers (JPEG, PNG, WebP, GIF, TIFF), libheif (HEIC/HEIF/AVIF) and LibRaw
// (RAW/DNG), with EXIF orientation applied, scaled while decoding where the format allows. BlurHash decoding.

#pragma once

#include <QByteArray>
#include <QImage>
#include <QSize>
#include <QString>

namespace ncp::media {

/// Decodes a file so that its longer side is at most `maxPixels` (0: full size).
QImage decodeFile(const QString &path, int maxPixels = 0, const QString &mimeType = {});
/// Decodes bytes (a server preview, an embedded thumbnail).
QImage decodeData(const QByteArray &data, int maxPixels = 0, const QString &mimeType = {});
/// The pixel size of an image file without decoding it, when cheap.
QSize imageSize(const QString &path);

bool isHeif(const QString &mimeType, const QString &name = {});

/// Decodes a BlurHash (https://blurha.sh) into a small image.
QImage decodeBlurHash(const QString &hash, int width = 32, int height = 32, double punch = 1.0);

} // namespace ncp::media
