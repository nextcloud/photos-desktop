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
/// memory-perf: decodes for a tile of `side` pixels: `fill` (cropped square tiles): the shorter side covers it, else the
/// longer side is `side`; never longer than `maxPixels` (domain::TileDecode). `side` 0: as `decodeFile`.
QImage decodeFileForTile(const QString &path, int maxPixels, int side, bool fill, const QString &mimeType = {});
/// memory-perf: scales a decoded picture down for a tile (as `decodeFileForTile`); unchanged when `side` is 0.
QImage scaleForTile(QImage image, int maxPixels, int side, bool fill);
/// memory-perf: the target of a tile-sized decode: a `side` (filled or fitted) or a `box` to cover (when valid).
struct TileTarget
{
    int side = 0;
    bool fill = true;
    QSize box;
    bool isSet() const { return side > 0 || (box.width() > 0 && box.height() > 0); }
    QSize sizeFor(const QSize &source, int maxPixels) const;
};
QImage decodeFileForTile(const QString &path, int maxPixels, const TileTarget &target, const QString &mimeType = {});
QImage scaleForTile(QImage image, int maxPixels, const TileTarget &target);
/// Decodes bytes (a server preview, an embedded thumbnail).
QImage decodeData(const QByteArray &data, int maxPixels = 0, const QString &mimeType = {});
/// The pixel size of an image file without decoding it, when cheap.
QSize imageSize(const QString &path);

bool isHeif(const QString &mimeType, const QString &name = {});
/// Whether a decoded picture of `size` stays within Qt's image allocation limit (`QImageReader::allocationLimit`,
/// 256 MB by default); decoders that bypass QImageReader (libheif) check it before they allocate.
bool fitsAllocationLimit(QSize size, int bytesPerPixel = 4);

/// Decodes a BlurHash (https://blurha.sh) into a small image.
QImage decodeBlurHash(const QString &hash, int width = 32, int height = 32, double punch = 1.0);

} // namespace ncp::media
