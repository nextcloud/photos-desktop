// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Free up space (SPEC §8.1.6, Apple §7.18.8): "Remove backed-up photos from this PC" for watched folders the user
// marked as "may be cleaned up" and for devices. Only verified uploads qualify: the ledger says uploaded, or matched
// by our own upload, the server's hash, the destination check or capture time and exact size — never a name-only or
// desktop-client match; right before each file goes the server must list it with exactly the local size (and the file
// id when known). Local copies go to the recycle bin / trash, never deleted outright; nothing newer than 30 days unless
// the user chooses. Blocking parts are for a worker thread.
// Ported in spirit from photos-apple: PhotosBackup/DeviceFreeUp.swift.

#pragma once

#include "BackupLedger.h"
#include "net/Client.h"

#include <QHash>
#include <QStringList>

#include <atomic>
#include <functional>
#include <vector>

namespace ncp::backup {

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

/// Whether a ledger row may ever be removed locally (state and how it was found on the server).
bool isVerifiable(const LedgerEntry &entry);

/// The files that may go, from done ledger rows of `roots` (source id → local root). A file must still be there with
/// the size and modification time the ledger has. Pure but for the file look-ups.
Plan plan(const std::vector<LedgerEntry> &rows, const QHash<QString, QString> &roots, double now);

/// Reads the done rows of the sources from the ledger (blocking).
std::vector<LedgerEntry> doneRows(const QString &databasePath, const QStringList &sourceIds);

struct Result
{
    int removed = 0;
    qint64 bytes = 0;
    /// Not on the server as expected (size or file id differ, or missing): kept.
    int notVerified = 0;
    /// Could not be moved to the trash: kept.
    int failed = 0;
    QString error;
};

/// Verifies each candidate on the server right before and moves it to the trash. `includeRecent` takes the files of
/// the last 30 days too. `moveToTrash` is `QFile::moveToTrash` unless a test passes another.
Result run(const Plan &plan, bool includeRecent, const net::ServerConnection &connection,
           const std::atomic<bool> *cancel = nullptr,
           const std::function<bool(const QString &)> &moveToTrash = {});

} // namespace CaptureFreeUp

} // namespace ncp::backup
