// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The EXIF the server extracted (`nc:metadata-photos-exif` and `nc:metadata-photos-ifd0`, stock Nextcloud 28+; JPEG,
// TIFF and WebP only, docs/reference/server/photos-server-api.md §3) for Insights and the loupe's exposure line
// (SPEC-2026-11-27 §7.1 row §16.5). Large properties, so they are asked for by file id in small batches. Blocking; for
// worker threads. Ported in spirit from photos-apple: PhotosNetworking/Photos/ExifAPI.swift (InsightsStore's reader).

#pragma once

#include "Client.h"
#include "model/Model.h"

#include <QHash>
#include <map>

namespace ncp::net {

namespace InsightsParser {
/// The EXIF and IFD0 tags of a resource as one flat `tag → value` map (IFD0 first, EXIF wins on a clash).
QHash<QString, QString> exifTags(const dav::Resource &resource);
/// SEARCH of these files (by `oc:fileid`) anywhere in the user's files, with their EXIF.
dav::Search search(const ServerConnection &connection, const QList<FileId> &fileIds);
} // namespace InsightsParser

class InsightsApi
{
public:
    /// The server's operator limit (100) allows 50 ids per request comfortably.
    static constexpr int batchSize = 50;

    InsightsApi(ServerConnection connection, CancelTokenPtr cancel = {});
    /// The EXIF tags of these files (at most `batchSize`); files the server did not return are missing.
    std::map<FileId, QHash<QString, QString>> exif(const QList<FileId> &fileIds) const;

private:
    DavClient m_dav;
};

} // namespace ncp::net
