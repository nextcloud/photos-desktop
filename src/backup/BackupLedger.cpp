// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "BackupLedger.h"

#include <QDateTime>
#include <QSet>

using namespace Qt::StringLiterals;

namespace ncp::backup {

namespace {
const QString columns = u"sourceId, relativePath, size, mtime, sha256, captureTime, state, serverPath, serverFileId, serverEtag, "
                        u"matchedBy, attempts, lastError, checkedAt, updatedAt, kind, pixelWidth, pixelHeight"_s;

QString sourceFilter(const QStringList &sourceIds, QList<store::SqlValue> &args, const QString &prefix = u" AND "_s)
{
    if (sourceIds.isEmpty())
        return {};
    for (const auto &id : sourceIds)
        args.append(id);
    return prefix + u"sourceId IN ("_s + store::placeholders(sourceIds.size()) + u')';
}
} // namespace

QString toString(LedgerState state)
{
    switch (state) {
    case LedgerState::Pending: return u"pending"_s;
    case LedgerState::Uploaded: return u"uploaded"_s;
    case LedgerState::Matched: return u"matched"_s;
    case LedgerState::Failed: return u"failed"_s;
    case LedgerState::Skipped: return u"skipped"_s;
    }
    return u"pending"_s;
}

LedgerState ledgerStateFromString(const QString &text)
{
    if (text == u"uploaded")
        return LedgerState::Uploaded;
    if (text == u"matched")
        return LedgerState::Matched;
    if (text == u"failed")
        return LedgerState::Failed;
    if (text == u"skipped")
        return LedgerState::Skipped;
    return LedgerState::Pending;
}

LocalResource LedgerEntry::resource() const
{
    LocalResource r;
    r.localIdentifier = sourceId + u'/' + relativePath;
    r.kind = kind;
    r.createdAt = captureTime.value_or(mtime);
    r.originalName = name();
    r.byteSize = size;
    r.pixelWidth = pixelWidth;
    r.pixelHeight = pixelHeight;
    r.contentHash = sha256;
    if (BackupMatcher::isRawName(r.originalName))
        r.rendition = LocalResource::Rendition::Raw;
    else if (BackupMatcher::isEditedName(r.originalName))
        r.rendition = LocalResource::Rendition::Edited;
    return r;
}

BackupLedger::BackupLedger(store::Database &db)
    : m_db(db)
{
}

LedgerEntry BackupLedger::read(const store::Statement &s)
{
    LedgerEntry e;
    e.sourceId = s.text(0);
    e.relativePath = s.text(1);
    e.size = s.int64(2);
    e.mtime = s.real(3);
    e.sha256 = s.text(4);
    e.captureTime = s.optReal(5);
    e.state = ledgerStateFromString(s.text(6));
    e.serverPath = s.text(7);
    e.serverFileId = s.optInt64(8);
    e.serverEtag = s.text(9);
    e.matchedBy = s.isNull(10) ? std::nullopt : matchReasonFromString(s.text(10));
    e.attempts = s.integer(11);
    e.lastError = s.text(12);
    e.checkedAt = s.optReal(13);
    e.updatedAt = s.real(14);
    e.kind = s.text(15) == u"video" ? MediaKind::Video : MediaKind::Image;
    e.pixelWidth = s.optInt(16);
    e.pixelHeight = s.optInt(17);
    return e;
}

std::optional<LedgerEntry> BackupLedger::entry(const QString &sourceId, const QString &relativePath) const
{
    auto s = m_db.prepare(u"SELECT "_s + columns + u" FROM backupFile WHERE sourceId = ? AND relativePath = ?"_s);
    s.bind(1, sourceId).bind(2, relativePath);
    if (s.step())
        return read(s);
    return std::nullopt;
}

QHash<QString, LedgerEntry> BackupLedger::entries(const QString &sourceId) const
{
    QHash<QString, LedgerEntry> result;
    auto s = m_db.prepare(u"SELECT "_s + columns + u" FROM backupFile WHERE sourceId = ?"_s);
    s.bind(1, sourceId);
    while (s.step()) {
        auto e = read(s);
        result.insert(e.relativePath, std::move(e));
    }
    return result;
}

std::optional<LedgerEntry> BackupLedger::doneBySha(const QString &sha256) const
{
    if (sha256.isEmpty())
        return std::nullopt;
    auto s = m_db.prepare(u"SELECT "_s + columns +
                          u" FROM backupFile WHERE sha256 = ? AND state IN ('uploaded', 'matched') AND serverPath IS NOT NULL "
                          u"ORDER BY (state = 'uploaded' OR matchedBy IN ('ownUpload', 'serverHash')) DESC, updatedAt DESC "
                          u"LIMIT 1"_s);
    s.bind(1, sha256);
    if (s.step())
        return read(s);
    return std::nullopt;
}

std::optional<LedgerEntry> BackupLedger::byServerFileId(FileId fileId) const
{
    auto s = m_db.prepare(u"SELECT "_s + columns + u" FROM backupFile WHERE serverFileId = ? ORDER BY updatedAt DESC LIMIT 1"_s);
    s.bind(1, fileId);
    if (s.step())
        return read(s);
    return std::nullopt;
}

void BackupLedger::upsert(const LedgerEntry &e)
{
    m_db.run(u"INSERT OR REPLACE INTO backupFile ("_s + columns + u") VALUES ("_s + store::placeholders(18) + u')',
             {e.sourceId,
              e.relativePath,
              e.size,
              e.mtime,
              store::sqlNullable(e.sha256),
              store::sqlValue(e.captureTime),
              toString(e.state),
              store::sqlNullable(e.serverPath),
              store::sqlValue(e.serverFileId),
              store::sqlNullable(e.serverEtag),
              e.matchedBy ? store::SqlValue(toString(*e.matchedBy)) : store::SqlValue(nullptr),
              qint64(e.attempts),
              store::sqlNullable(e.lastError),
              store::sqlValue(e.checkedAt),
              e.updatedAt > 0 ? e.updatedAt : double(QDateTime::currentMSecsSinceEpoch()) / 1000.0,
              e.kind == MediaKind::Video ? u"video"_s : u"image"_s,
              store::sqlValue(e.pixelWidth),
              store::sqlValue(e.pixelHeight)});
}

void BackupLedger::remove(const QString &sourceId, const QString &relativePath)
{
    m_db.run(u"DELETE FROM backupFile WHERE sourceId = ? AND relativePath = ?"_s, {sourceId, relativePath});
}

int BackupLedger::removeMissing(const QString &sourceId, const QSet<QString> &present)
{
    QStringList gone;
    auto s = m_db.prepare(u"SELECT relativePath FROM backupFile WHERE sourceId = ? AND state NOT IN ('uploaded', 'matched')"_s);
    s.bind(1, sourceId);
    while (s.step()) {
        const QString path = s.text(0);
        if (!present.contains(path))
            gone.append(path);
    }
    if (gone.isEmpty())
        return 0;
    m_db.transaction([&] {
        for (const auto &path : gone)
            remove(sourceId, path);
    });
    return int(gone.size());
}

int BackupLedger::removeSource(const QString &sourceId)
{
    return m_db.run(u"DELETE FROM backupFile WHERE sourceId = ? AND state NOT IN ('uploaded', 'matched')"_s, {sourceId});
}

BackupLedger::Counts BackupLedger::counts(const QStringList &sourceIds) const
{
    Counts c;
    QList<store::SqlValue> args;
    const QString where = sourceFilter(sourceIds, args, u" WHERE "_s);
    auto s = m_db.prepare(u"SELECT state, matchedBy, lastError, COUNT(*), SUM(size) FROM backupFile"_s + where +
                          u" GROUP BY state, matchedBy, lastError"_s);
    s.bindAll(args);
    while (s.step()) {
        const auto state = ledgerStateFromString(s.text(0));
        const int n = s.integer(3);
        switch (state) {
        case LedgerState::Pending:
            c.pending += n;
            c.pendingBytes += s.int64(4);
            break;
        case LedgerState::Uploaded: c.uploaded += n; break;
        case LedgerState::Matched:
            c.matched += n;
            if (s.text(1) == toString(MatchReason::DesktopClient))
                c.desktopClient += n;
            break;
        case LedgerState::Failed:
            c.failed += n;
            c.pendingBytes += s.int64(4);
            break;
        case LedgerState::Skipped:
            c.skipped += n;
            if (s.text(2) == SkipReason::onlineOnly)
                c.onlineOnly += n;
            break;
        }
    }
    return c;
}

std::vector<LedgerEntry> BackupLedger::list(LedgerState state, int limit, const QStringList &sourceIds,
                                            const std::optional<QString> &reason) const
{
    QList<store::SqlValue> args{toString(state)};
    QString sql = u"SELECT "_s + columns + u" FROM backupFile WHERE state = ?"_s;
    if (reason) {
        sql += state == LedgerState::Skipped ? u" AND lastError = ?"_s : u" AND matchedBy = ?"_s;
        args.append(*reason);
    }
    sql += sourceFilter(sourceIds, args);
    sql += u" ORDER BY coalesce(captureTime, mtime) DESC LIMIT "_s + QString::number(limit);
    auto s = m_db.prepare(sql);
    s.bindAll(args);
    std::vector<LedgerEntry> result;
    while (s.step())
        result.push_back(read(s));
    return result;
}

} // namespace ncp::backup
