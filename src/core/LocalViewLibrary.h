// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// win-shell: "Show in Library" for a file opened in the local viewer (SPEC-2026-11-27 §8.5). The photo is found in the
// account's library, without asking the server:
//   1. the file lies in a folder the Nextcloud desktop client syncs: its journal names the file id of that path (SPEC
//      §5.6; read-only), or its path below the sync folder's remote folder is a path of the index;
//   2. otherwise the index has a photo of the same name and size, or of the same size and capture time (a copy that
//      was uploaded by the Apple app or the backup under the same or another name).
// Archived photos and the motion halves of Live Photos are never returned (the Library does not show them). Blocking.

#pragma once

#include "model/Model.h"
#include "store/DesktopClient.h"

#include <QList>
#include <QString>

#include <optional>

namespace ncp::core::LocalViewLibrary {

/// The path in the user's tree (`/Photos/2026/IMG_1.jpg`) of a local file inside one of the sync folders.
QString serverPathFor(const QString &localPath, const QList<store::DesktopClient::SyncFolder> &folders);

/// The file id the desktop client's journal records for a local file inside one of the sync folders.
std::optional<FileId> journalFileId(const QString &localPath, const QList<store::DesktopClient::SyncFolder> &folders);

struct Query
{
    /// The path in the user's tree when the file is in a sync folder (else empty).
    QString serverPath;
    QString name;
    qint64 size = -1;
    /// Unix seconds of the EXIF capture time, when the file has one.
    std::optional<double> capturedAt;
};

/// How the photo was found (for the automation hook and the log).
enum class Match { None, Journal, Path, NameAndSize, SizeAndTime };

struct Result
{
    FileId fileId = 0;
    Match match = Match::None;
};

/// Looks the photo up in the index at `databasePath` (opened read-only). `journalId` (from the desktop client) wins
/// when the index has that file.
Result find(const QString &databasePath, const Query &query, std::optional<FileId> journalId = std::nullopt);

/// The name of a match, for the automation hook ("journal", "path", "name-size", "size-time", "").
QString matchName(Match match);

} // namespace ncp::core::LocalViewLibrary
