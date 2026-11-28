// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "CaptureFreeUp.h"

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

bool isVerifiable(const LedgerEntry &entry)
{
    if (entry.serverPath.isEmpty())
        return false;
    if (entry.state == LedgerState::Uploaded)
        return true;
    if (entry.state != LedgerState::Matched || !entry.matchedBy)
        return false;
    switch (*entry.matchedBy) {
    case MatchReason::OwnUpload:
    case MatchReason::ServerHash:
    case MatchReason::ServerDestination:
    case MatchReason::ServerTimeSize: // capture second and exact size; the size is checked again before
        return true;
    case MatchReason::ServerTimeName: // name-only and converted copies never qualify
    case MatchReason::DesktopClient:  // the desktop client would delete it on the server too
    case MatchReason::User:
        return false;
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
        if (!info.isFile() || info.size() != row.size ||
            std::abs(double(info.lastModified(QTimeZone::UTC).toMSecsSinceEpoch()) / 1000.0 - row.mtime) > 0.001)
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

Result run(const Plan &plan, bool includeRecent, const net::ServerConnection &connection, const std::atomic<bool> *cancel,
           const std::function<bool(const QString &)> &moveToTrash)
{
    Result result;
    const net::Uploader uploader(connection);
    for (const auto &candidate : plan.candidates) {
        if (cancel && cancel->load())
            break;
        if (candidate.recent && !includeRecent)
            continue;
        // The file must still be the one that was backed up.
        const QFileInfo info(candidate.localPath);
        if (!info.isFile() || info.size() != candidate.entry.size) {
            ++result.notVerified;
            continue;
        }
        std::optional<net::UploadedFile> server;
        try {
            server = uploader.stat(candidate.entry.serverPath);
        } catch (const net::NetworkError &error) {
            // Without an answer nothing is removed; the rest would fail the same way.
            result.error = error.description();
            break;
        }
        const bool sameFile = server && server->size == candidate.entry.size &&
                              (!candidate.entry.serverFileId || server->fileId == *candidate.entry.serverFileId);
        if (!sameFile) {
            ++result.notVerified;
            continue;
        }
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
