// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Edits written into files (EDIT-FORMAT §6): the edited picture encoded with the original's metadata, the original kept
// as a labelled file version ("Original (Nextcloud Photos)", never expired by Nextcloud), and restoring it. Blocking;
// for worker threads.
// Ported in spirit from photos-apple: PhotosMedia/Editing/FileVersions.swift, PhotoEditing.swift (write).

#pragma once

#include "EditRecipe.h"
#include "model/Model.h"
#include "net/Client.h"

#include <QImage>

namespace ncp::edit::files {

inline const QString originalLabel = QStringLiteral("Original (Nextcloud Photos)");

/// The original's format can be written back over it (JPEG, PNG); others are saved as a copy only.
bool canRewrite(const QString &fileName);

/// The EXIF segment (APP1 `Exif\0\0…`) of a JPEG, its orientation set to 1 (the pixels are upright now); empty when none.
QByteArray exifSegment(const QByteArray &jpeg);
/// Inserts an APP1 segment after the SOI marker of a JPEG (replacing an APP1 Exif segment it has).
QByteArray withExif(const QByteArray &jpeg, const QByteArray &segment);
/// Sets the orientation tag (0x0112) of an APP1 Exif segment to 1, in place. False when there is none.
bool resetOrientation(QByteArray &segment);

/// The picture encoded as `format` ("jpg" or "png"), JPEG at quality 92 with the original's EXIF.
QByteArray encode(const QImage &image, const QString &format, const QByteArray &original);

struct Version
{
    QString id;
    QString label;
};

/// The file's versions, the current one included (its id is the file's modification time on Nextcloud 36).
std::vector<Version> versions(const net::DavClient &dav, FileId fileId);
/// Labels the current version `Original (Nextcloud Photos)` unless a version has that label already, and reads it back.
/// False (and nothing may be overwritten) when the server lists no versions or does not keep the label.
bool keepOriginal(const net::DavClient &dav, FileId fileId, double modifiedAt);
/// Puts the labelled original back as the file (`MOVE` to the restore target with `Overwrite: T`).
void restoreOriginal(const net::DavClient &dav, FileId fileId);
/// Writes `data` to the user path, with `If-Match` of `etag` (or `If-None-Match: *` when empty). Returns the status.
int put(const net::DavClient &dav, const QString &userPath, const QByteArray &data, const QString &etag, const QByteArray &contentType);

} // namespace ncp::edit::files
