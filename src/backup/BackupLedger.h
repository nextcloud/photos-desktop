// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The backup ledger (SPEC §7.17.3): table `backupFile` of the backup account's database, one row per local file
// (source + relative path). States as Apple §7.18.3; `matchedBy` as `MatchReason`. A file renamed or moved within the
// sources is recognised by its SHA-256. Ported in spirit from photos-apple: PhotosBackup/BackupEngine+Ledger.swift.

#pragma once

#include "BackupMatcher.h"
#include "store/Sqlite.h"

#include <QHash>
#include <QString>

#include <optional>
#include <vector>

namespace ncp::backup {

/// Per-file state (Apple §7.18.3; `reconciling`, `queued` and `uploading` are phases of a pass, not stored).
enum class LedgerState { Pending, Uploaded, Matched, Failed, Skipped };
QString toString(LedgerState state);
LedgerState ledgerStateFromString(const QString &text);

/// Why a row is `Skipped`.
namespace SkipReason {
inline const QString onlineOnly = QStringLiteral("online-only");
inline const QString excludedByDate = QStringLiteral("before-date");
}

struct LedgerEntry
{
    QString sourceId;
    QString relativePath;
    qint64 size = 0;
    double mtime = 0;
    QString sha256;
    std::optional<double> captureTime;
    LedgerState state = LedgerState::Pending;
    QString serverPath;
    std::optional<FileId> serverFileId;
    QString serverEtag;
    std::optional<MatchReason> matchedBy;
    int attempts = 0;
    QString lastError;
    /// When the server was last asked about the file and did not have it (layer 4).
    std::optional<double> checkedAt;
    double updatedAt = 0;
    MediaKind kind = MediaKind::Image;
    std::optional<int> pixelWidth;
    std::optional<int> pixelHeight;

    bool isDone() const { return state == LedgerState::Uploaded || state == LedgerState::Matched; }
    QString name() const { return relativePath.section(u'/', -1); }
    /// The resource the matcher looks at.
    LocalResource resource() const;
};

class BackupLedger
{
public:
    explicit BackupLedger(store::Database &db);

    std::optional<LedgerEntry> entry(const QString &sourceId, const QString &relativePath) const;
    /// All rows of a source by relative path.
    QHash<QString, LedgerEntry> entries(const QString &sourceId) const;
    /// A done row (uploaded or matched) with this content: the same file under another name or in another source.
    /// Rows whose server copy is known by content (our upload, `ownUpload`, `serverHash`) come first.
    std::optional<LedgerEntry> doneBySha(const QString &sha256) const;
    /// A row for this server file (the Library's "Backed up from this computer").
    std::optional<LedgerEntry> byServerFileId(FileId fileId) const;
    void upsert(const LedgerEntry &entry);
    void remove(const QString &sourceId, const QString &relativePath);
    /// Removes the rows of files that are gone, except done ones (they keep their history for rename detection).
    int removeMissing(const QString &sourceId, const QSet<QString> &present);
    /// Removes every row of a source that is not done (the source was removed).
    int removeSource(const QString &sourceId);

    struct Counts
    {
        int pending = 0, uploaded = 0, matched = 0, failed = 0, skipped = 0, desktopClient = 0, onlineOnly = 0;
        qint64 pendingBytes = 0;
    };
    Counts counts(const QStringList &sourceIds = {}) const;
    /// Rows in a state (newest capture first), at most `limit`. With `reason`, only those matched by / skipped for it.
    std::vector<LedgerEntry> list(LedgerState state, int limit, const QStringList &sourceIds = {},
                                  const std::optional<QString> &reason = std::nullopt) const;

private:
    static LedgerEntry read(const store::Statement &statement);
    store::Database &m_db;
};

} // namespace ncp::backup
