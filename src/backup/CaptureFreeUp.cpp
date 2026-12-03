// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "CaptureFreeUp.h"
#include "BackupRemote.h"

#include "net/Uploader.h"
#include "store/AccountStore.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QTimeZone>

#include <cmath>

Q_LOGGING_CATEGORY(lcCaptureFreeUp, "ncp.capture.freeup")

namespace ncp::backup::CaptureFreeUp {

namespace {
double mtimeOf(const QFileInfo &info)
{
    return double(info.lastModified(QTimeZone::UTC).toMSecsSinceEpoch()) / 1000.0;
}
} // namespace

bool isVerifiable(const LedgerEntry &entry)
{
    if (entry.serverPath.isEmpty() || entry.sha256.isEmpty())
        return false;
    if (entry.state == LedgerState::Uploaded)
        return true;
    if (entry.state != LedgerState::Matched || !entry.matchedBy)
        return false;
    switch (*entry.matchedBy) {
    case MatchReason::OwnUpload:  // the same content as a file we uploaded
    case MatchReason::ServerHash: // the server's hash of the content
        return true;
    case MatchReason::ServerDestination: // same name and size: maybe another photo
    case MatchReason::ServerTimeSize:    // same second and size: maybe another photo
    case MatchReason::ServerTimeName:    // name only
    case MatchReason::ServerConverted:   // a converted copy is not the original
    case MatchReason::DesktopClient:     // the desktop client would delete it on the server too
    case MatchReason::User:
        return false;
    }
    return false;
}

bool serverHasContent(const LedgerEntry &entry, const net::UploadedFile &server)
{
    if (entry.sha256.isEmpty() || server.size != entry.size || server.fileId <= 0)
        return false;
    if (entry.serverFileId && server.fileId != *entry.serverFileId)
        return false;
    if (server.hasSha256(entry.sha256))
        return true;
    // Our own upload, and the file has not changed on the server since (its ETag changes with every new content).
    return entry.state == LedgerState::Uploaded && !entry.serverEtag.isEmpty() && server.etag == entry.serverEtag;
}

bool localUnchanged(const LedgerEntry &entry, const QString &path, const net::CancelTokenPtr &cancel)
{
    const QFileInfo info(path);
    if (!info.isFile() || info.size() != entry.size || std::abs(mtimeOf(info) - entry.mtime) > 0.001)
        return false;
    if (entry.sha256.isEmpty())
        return false;
    const QString now = net::Uploader::sha256(path, cancel);
    return !now.isEmpty() && now.compare(entry.sha256, Qt::CaseInsensitive) == 0;
}

bool verifyOnServer(const LedgerEntry &entry, const net::Uploader &uploader, const BackupRemote *remote)
{
    const auto server = uploader.stat(entry.serverPath);
    if (!server)
        return false;
    if (serverHasContent(entry, *server))
        return true;
    // The companion's hash index (SERVER-COMPANION §S3): it must still name this very file.
    if (remote && remote->hasHashLookup() && entry.matchedBy == MatchReason::ServerHash && server->size == entry.size &&
        server->fileId > 0 && (!entry.serverFileId || server->fileId == *entry.serverFileId)) {
        const auto found = remote->lookupHashes({entry.sha256.toLower()});
        const auto it = found.constFind(entry.sha256.toLower());
        return it != found.constEnd() && it->fileId == server->fileId;
    }
    return false;
}

Plan plan(const std::vector<LedgerEntry> &rows, const QHash<QString, QString> &roots, double now)
{
    Plan result;
    for (const auto &row : rows) {
        if (!isVerifiable(row))
            continue;
        const QString root = roots.value(row.sourceId);
        if (root.isEmpty())
            continue;
        Candidate candidate;
        candidate.entry = row;
        candidate.localPath = QDir(root).filePath(row.relativePath);
        const QFileInfo info(candidate.localPath);
        if (!info.isFile() || info.size() != row.size || std::abs(mtimeOf(info) - row.mtime) > 0.001)
            continue; // changed since it was backed up: not the file the server has
        candidate.recent = now - row.captureTime.value_or(row.mtime) < recentDays * 24 * 3600;
        ++result.count;
        result.bytes += row.size;
        if (candidate.recent) {
            ++result.recentCount;
            result.recentBytes += row.size;
        }
        result.candidates.push_back(std::move(candidate));
    }
    return result;
}

std::vector<LedgerEntry> doneRows(const QString &databasePath, const QStringList &sourceIds)
{
    std::vector<LedgerEntry> rows;
    if (sourceIds.isEmpty())
        return rows;
    try {
        store::AccountStore store(databasePath, store::Database::Mode::ReadOnly);
        BackupLedger ledger(store.db());
        rows = ledger.list(LedgerState::Uploaded, 1'000'000, sourceIds);
        auto matched = ledger.list(LedgerState::Matched, 1'000'000, sourceIds);
        rows.insert(rows.end(), matched.begin(), matched.end());
    } catch (const store::SqlError &error) {
        qCWarning(lcCaptureFreeUp) << "ledger:" << error.message();
    }
    return rows;
}

Result run(const Plan &plan, bool includeRecent, const net::ServerConnection &connection,
           const net::CancelTokenPtr &cancel, const std::function<bool(const QString &)> &moveToTrash,
           const ServerFeatures &features)
{
    Result result;
    const net::Uploader uploader(connection, cancel);
    const BackupRemote remote(connection, features, cancel);
    auto cancelled = [&] { return cancel && cancel->isCancelled(); };
    for (const auto &candidate : plan.candidates) {
        result.cancelled = cancelled();
        if (result.cancelled)
            break;
        if (candidate.recent && !includeRecent)
            continue;
        if (!isVerifiable(candidate.entry)) {
            ++result.notVerified;
            continue;
        }
        // The file must still be the one that was backed up: size, time and content, read again now (the plan may be
        // old).
        if (!localUnchanged(candidate.entry, candidate.localPath, cancel)) {
            result.cancelled = cancelled();
            if (result.cancelled)
                break;
            ++result.notVerified;
            continue;
        }
        bool verified = false;
        try {
            verified = verifyOnServer(candidate.entry, uploader, &remote);
        } catch (const net::NetworkError &error) {
            // Without an answer nothing is removed; the rest would fail the same way.
            if (error.kind() == net::NetworkError::Kind::Cancelled)
                result.cancelled = true;
            else
                result.error = error.description();
            break;
        }
        if (!verified) {
            ++result.notVerified;
            continue;
        }
        result.cancelled = cancelled();
        if (result.cancelled)
            break;
        const bool moved = moveToTrash ? moveToTrash(candidate.localPath) : QFile::moveToTrash(candidate.localPath);
        if (moved) {
            ++result.removed;
            result.bytes += candidate.entry.size;
        } else {
            ++result.failed;
        }
    }
    return result;
}

} // namespace ncp::backup::CaptureFreeUp
