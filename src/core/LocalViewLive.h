// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// win-shell: Live Photo pairs among local files (the local viewer, SPEC-2026-11-27 §8.5). An iPhone's Live Photo is a
// still
// (`IMG_0101.HEIC` or `.JPG`) and a short QuickTime movie of the same name next to it (`IMG_0101.MOV`). Both carry the
// same content identifier: the still in Apple's maker note (tag 0x0011), the movie as the QuickTime metadata item
// `com.apple.quicktime.content.identifier`. A pair is a still and a movie of the same base name in the same folder
// whose identifiers match; when either file has none (exports, other apps) the name alone decides. Blocking; reads at
// most a few hundred KB of each file.

#pragma once

#include <QString>
#include <QStringList>

namespace ncp::core::LocalViewLive {

/// Whether the file can be the still of a Live Photo (HEIC, HEIF, JPEG).
bool canBeStill(const QString &fileName);
/// Whether the file can be the motion of a Live Photo (MOV).
bool canBeMotion(const QString &fileName);

/// The UUIDs (`8-4-4-4-12` upper-case hex, as Apple writes the content identifier) in `data`.
QStringList uuidsIn(const QByteArray &data);
/// The identifiers a still may carry: the UUIDs in its first 512 KB (where the Exif block of a JPEG and of an
/// iPhone HEIC is).
QStringList stillIdentifiers(const QString &path);
/// The identifiers in a QuickTime movie's `moov` box (found by walking the top-level boxes; the box is at the end of
/// camera recordings). Empty when there is no `moov` or it is larger than 8 MB.
QStringList motionIdentifiers(const QString &path);

/// The motion file of the Live Photo whose still is `stillPath`; empty when there is none.
QString motionFor(const QString &stillPath);

/// `files` without the motion halves of Live Photos whose still is in `files` too (the folder as the local viewer
/// steps through it). `keep` (the file the user opened) always stays.
QStringList withoutMotionHalves(const QStringList &files, const QString &keep = {});

} // namespace ncp::core::LocalViewLive
