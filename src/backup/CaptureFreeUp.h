// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Free up space (SPEC-2026-11-27 §8.1.6, Apple §7.18.8): "Remove backed-up photos from this PC" for watched folders the
// user marked as "may be cleaned up" and for devices. Only files whose content is verified on the server qualify: the
// ledger says uploaded by us, or matched by content (the same content as an own upload, the server's hash) — never a
// match by name, size, time or destination, a converted copy or a desktop-client match. Right before each file goes,
// the local file is read again (its SHA-256 must still be the ledger's) and the server must list the file with exactly
// that size, the same file id when known, and the same content: the SHA-256 among its checksums, or — for our own
// upload — still the version that upload created. Local copies go to the recycle bin / trash, never deleted outright;
// nothing newer than 30 days unless the user chooses. Blocking parts are for a worker thread.
// Ported in spirit from photos-apple: PhotosBackup/DeviceFreeUp.swift.

#pragma once

#include "BackupLedger.h"
#include "net/Client.h"
#include "net/Uploader.h"

#include <QHash>
#include <QStringList>

#include <atomic>
#include <functional>
#include <vector>

namespace ncp::backup {

class BackupRemote;

namespace CaptureFreeUp {

/// Files newer than this stay unless the user includes them.
constexpr double recentDays = 30;

struct Candidate
{
    LedgerEntry entry;
    QString localPath;
    /// Captured within the last 30 days.
    bool recent = false;
};

struct Plan
{
    std::vector<Candidate> candidates;
    int count = 0, recentCount = 0;
    qint64 bytes = 0, recentBytes = 0;
};

/// Whether a ledger row may ever be removed locally (state and how it was found on the server): uploaded by us, or
/// matched by content (`ownUpload`, `serverHash`), with a server path and a SHA-256.
bool isVerifiable(const LedgerEntry &entry);

/// Whether `server` (asked right before) holds the content of `entry`: exactly its size, the same file id when the
/// ledger knows it, and the same content — the server lists the entry's SHA-256 among the file's checksums, or the row
/// is our own upload and the file still has the ETag that upload got. Name, size and time alone never count.
bool serverHasContent(const LedgerEntry &entry, const net::UploadedFile &server);

/// Whether the local file at `path` is still the one in the ledger: the same size and modification time, and its
/// SHA-256, read again now, equal to the ledger's. False when cancelled.
bool localUnchanged(const LedgerEntry &entry, const QString &path, const net::CancelTokenPtr &cancel = {});

/// Asks the server about one row right before its local copy goes: the file at its server path (`serverHasContent`),
/// or — for a row the companion's hash lookup matched (SERVER-COMPANION §S3) and a file without a checksum — the same
/// file found by that lookup again. Throws `net::NetworkError` when the server cannot be asked.
bool verifyOnServer(const LedgerEntry &entry, const net::Uploader &uploader, const BackupRemote *remote = nullptr);

/// The files that may go, from done ledger rows of `roots` (source id → local root). A file must still be there with
/// the size and modification time the ledger has. Pure but for the file look-ups.
Plan plan(const std::vector<LedgerEntry> &rows, const QHash<QString, QString> &roots, double now);

/// Reads the done rows of the sources from the ledger (blocking).
std::vector<LedgerEntry> doneRows(const QString &databasePath, const QStringList &sourceIds);

struct Result
{
    int removed = 0;
    qint64 bytes = 0;
    /// Not on the server as expected (content, size or file id differ, or missing), or changed locally: kept.
    int notVerified = 0;
    /// Could not be moved to the trash: kept.
    int failed = 0;
    /// Stopped by `cancel` before the end.
    bool cancelled = false;
    QString error;
};

/// Verifies each candidate locally and on the server right before and moves it to the trash. `includeRecent` takes
/// the files of the last 30 days too. `cancel` stops it between files (and aborts a request or a hash under way).
/// `features` tells whether the companion's hash lookup may be asked. `moveToTrash` is `QFile::moveToTrash` unless a
/// test passes another.
Result run(const Plan &plan, bool includeRecent, const net::ServerConnection &connection,
           const net::CancelTokenPtr &cancel = {}, const std::function<bool(const QString &)> &moveToTrash = {},
           const ServerFeatures &features = {});

} // namespace CaptureFreeUp

} // namespace ncp::backup
