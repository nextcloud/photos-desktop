// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// What the backup asks the server (SPEC §7.17.4): layer 3, the companion's content-hash lookup (SERVER-COMPANION §S3),
// and layer 4, the reconciliation SEARCH over the whole home for a time window. Blocking; for the backup thread.
// Ported from photos-apple: PhotosBackup/BackupDependencies.swift (`PhotosBackupRemote.candidates`).

#pragma once

#include "BackupMatcher.h"
#include "net/PhotosApi.h"

#include <QHash>
#include <QStringList>

namespace ncp::backup {

class BackupRemote
{
public:
    BackupRemote(net::ServerConnection connection, ServerFeatures features, net::CancelTokenPtr cancel = {});

    /// The most server files asked for one round's time window (without a limit Nextcloud answers 100).
    static constexpr int candidateLimit = 20'000;
    /// How many hashes one lookup asks.
    static constexpr int hashBatch = 500;

    /// Media files whose capture time lies in [start − 14 h, end + 14 h] (EXIF read without offset) or whose
    /// modification time lies in [start, end].
    std::vector<RemoteCandidate> candidates(double start, double end) const;

    bool hasHashLookup() const { return m_features.has(ServerFeature::ContentHash); }
    /// sha256 → the server files with that content.
    QHash<QString, RemoteCandidate> lookupHashes(const QStringList &sha256) const;

    /// The search's body (for tests).
    static dav::Search candidateSearch(const net::ServerConnection &connection, const QStringList &mimeTypes, double start,
                                       double end);

    const net::ServerConnection &connection() const { return m_api.connection(); }
    const net::DavClient &dav() const { return m_api.dav(); }
    const net::PhotosApi &api() const { return m_api; }

private:
    net::PhotosApi m_api;
    ServerFeatures m_features;
};

} // namespace ncp::backup
