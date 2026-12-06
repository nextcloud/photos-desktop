// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Local photo and video files: which files of a selection or a dropped folder get uploaded (SPEC §7.16, §6.4), the
// neighbours of a file in its folder and what the file says about itself (the local viewer, §8.5), and whether a file
// is on the user's Nextcloud already (a simple name + size matcher; the backup matcher of §8.1.4 replaces it).

#pragma once

#include "model/Model.h"
#include "net/Client.h"

#include <QDateTime>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QVariantMap>

#include <optional>
#include <vector>

namespace ncp::core::LocalFiles {

/// Whether a file name looks like a photo or video (by its extension; RAW and HEIC included). The backup's classifier
/// (`backup::LocalFiles::kindOf`), so manual uploads and the backup take the same files.
bool isMedia(const QString &fileName);
bool isVideo(const QString &fileName);

/// A file to upload and the folder below the destination it goes into (`""` for the destination itself).
struct UploadSource
{
    QString path;
    QString subfolder;
    bool operator==(const UploadSource &) const = default;
};

/// Files and folders (file paths or `file:` URLs) → the photos and videos to upload. A folder keeps its name and its
/// structure below the destination (`Trip/Day 1/IMG_1.jpg`); hidden files and folders, folders with a `.nomedia` file
/// and files that are not photos or videos are left out. The order is stable (folders sorted by name).
/// Walks the folders it is given: for a big folder this takes long, so not on the GUI thread (`hasFolder`).
std::vector<UploadSource> expandForUpload(const QStringList &pathsOrUrls);
/// The sources without the ones whose file came before in the list; the order of the others stays.
std::vector<UploadSource> uniqueSources(std::vector<UploadSource> sources);
/// Whether one of the entries is a folder (its files are found by walking it).
bool hasFolder(const QStringList &pathsOrUrls);

/// A path from a file path or a `file:` URL; empty for other URLs.
QString localPath(const QString &pathOrUrl);

/// The photos and videos in a file's folder, in the file manager's order (natural, case-insensitive).
QStringList neighbours(const QString &file);

/// What the local viewer shows about a file: `size`, `width`, `height`, `date` (Unix seconds: EXIF capture time when
/// there is one, else the modification time), `dateFromExif`, `camera`, `lens`, `exposure`, `mimeType`, `name`, `folder`.
QVariantMap fileInfo(const QString &file);

/// The EXIF capture time of a file, when it has one (needs Exiv2).
std::optional<QDateTime> captureTime(const QString &file);

/// The SEARCH that finds a file of this name and size in the timeline folders.
dav::Search presenceSearch(const net::ServerConnection &connection, const QStringList &folders, const QString &name,
                           qint64 size);

/// The file id of a file with this name and size in the timeline folders, if there is one. Blocking; throws NetworkError.
std::optional<FileId> findOnServer(const net::ServerConnection &connection, const QStringList &folders,
                                   const QString &name, qint64 size, const net::CancelTokenPtr &cancel = {});

} // namespace ncp::core::LocalFiles
