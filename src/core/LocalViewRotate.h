// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// win-shell: rotating a local photo in the local viewer (SPEC-2026-11-27 §8.5). A JPEG turns losslessly: only its EXIF
// orientation (tag 0x0112 of IFD0) changes, and an XMP `tiff:Orientation` with it — the picture data stays as it is.
// When the tag is there, two bytes of the file are rewritten in place; when it is missing, IFD0 is copied to the end
// of the Exif block with the tag added (every other offset stays valid), or a minimal Exif block is inserted. Anything
// else (HEIC, PNG, RAW, an Exif block this code does not understand) is saved as a rotated copy instead. Blocking.

#pragma once

#include <QByteArray>
#include <QImage>
#include <QList>
#include <QString>

namespace ncp::core::LocalViewRotate {

/// The EXIF orientation (1–8) after turning the picture as it is shown by a quarter turn.
int rotated(int orientation, bool clockwise);
/// Quarter turns (clockwise, 0–3) → the orientation for an upright picture turned that far.
int orientationForTurns(int quarterTurns);

/// What a JPEG's header (its bytes up to the first scan) says about its orientation.
struct JpegInfo
{
    bool isJpeg = false;
    /// The Exif block could be read (or there is none, which is fine too).
    bool understood = false;
    int orientation = 1;
    bool hasExif = false;
    /// File offset of the orientation's two value bytes in IFD0; -1 when IFD0 has no orientation tag.
    qint64 orientationOffset = -1;
    bool bigEndian = false;
    /// File offset of the digit of an XMP `tiff:Orientation`; -1 when there is none.
    qint64 xmpDigitOffset = -1;
    /// Where the first scan (SOS) starts: everything before it is header.
    qint64 headerLength = 0;
    /// The Exif APP1 segment (its marker) and its total length (marker included); the TIFF header's offset and IFD0.
    qint64 exifSegment = -1;
    qint64 exifSegmentLength = 0;
    qint64 tiffStart = -1;
    quint32 ifd0 = 0;
    int ifd0Count = 0;
    /// Where a new Exif segment goes: after SOI, or after a JFIF APP0 that comes first.
    qint64 insertAt = 2;
};
JpegInfo readJpeg(const QByteArray &header);

/// How a rotation is written: a few bytes changed in place, or a new header that replaces the first `replaceLength`
/// bytes of the file (the rest is copied unchanged).
struct Plan
{
    bool ok = false;
    int orientation = 1;
    struct Patch
    {
        qint64 offset = 0;
        QByteArray bytes;
    };
    QList<Patch> patches;
    QByteArray newHeader;
    qint64 replaceLength = 0;
};
Plan planJpeg(const QByteArray &header, bool clockwise);
/// The header with the plan applied (for tests and for the rewrite).
QByteArray applied(const QByteArray &header, const Plan &plan);

/// Whether a file can be turned in place (a JPEG whose header this code understands and that can be written).
bool canRotateInPlace(const QString &path);
/// Turns a JPEG by a quarter turn, losslessly. False (and the file unchanged) when it cannot.
bool rotateInPlace(const QString &path, bool clockwise, QString *error = nullptr);

/// The picture turned by `quarterTurns` clockwise quarter turns.
QImage turned(const QImage &image, int quarterTurns);
/// Decodes `source` (upright, any format the app reads), turns it and saves it to `target` (JPEG at quality 95, or
/// PNG/WebP/TIFF by `target`'s suffix). The capture time of the original is kept as the copy's modification time.
bool saveRotatedCopy(const QString &source, const QString &target, int quarterTurns, QString *error = nullptr);

} // namespace ncp::core::LocalViewRotate
