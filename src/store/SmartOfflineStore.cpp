// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosStore/Queries/SmartOfflineStore.swift.

#include "SmartOfflineStore.h"

using namespace Qt::StringLiterals;

namespace ncp::store {

namespace SO = domain::SmartOffline;
namespace CI = domain::CacheImportance;

void SmartOfflineStore::createTables(Database &db)
{
    db.exec(QString::fromUtf16(uR"SQL(
CREATE TABLE IF NOT EXISTS smartOfflineFile (
    fileId INTEGER PRIMARY KEY,
    etag TEXT NOT NULL,
    quality TEXT NOT NULL,
    localPath TEXT NOT NULL,
    bytes INTEGER NOT NULL,
    keptAt REAL NOT NULL,
    reason TEXT NOT NULL
);
)SQL"));
}

static const char16_t visible[] = u"m.isLivePhotoVideo = 0 AND m.isArchived = 0 AND m.fileId NOT IN (SELECT fileId FROM offlineFile)";

std::vector<SO::Candidate> SmartOfflineStore::candidates(const QDateTime &now)
{
    const qint64 nowSeconds = now.toSecsSinceEpoch();
    const QDateTime local = now.toLocalTime();
    const double recentStart = double(local.addMonths(-CI::recentMonths).toSecsSinceEpoch());
    const double albumStart = double(nowSeconds) - CI::albumWindowDays * 86'400;
    const double viewedStart = double(nowSeconds) - CI::viewedWindowDays * 86'400;
    // The coming days' month and day ("On this day" of earlier years; the scorer checks the year).
    QStringList days;
    for (int day = 0; day < CI::upcomingDays; ++day)
        days << u"'"_s + local.date().addDays(day).toString(u"MMdd"_s) + u"'"_s;
    const QString sql = QString::fromUtf16(uR"SQL(
WITH r(fileId, roles) AS (
    SELECT fileId, roles FROM cacheRole
    UNION ALL SELECT coverFileId, 1 FROM album WHERE coverFileId IS NOT NULL
    UNION ALL SELECT lastPhotoFileId, 1 FROM album WHERE coverFileId IS NULL AND lastPhotoFileId IS NOT NULL
    UNION ALL SELECT coverFileId, 1 FROM place WHERE coverFileId IS NOT NULL
    UNION ALL SELECT coverFileId, 1 FROM tag WHERE coverFileId IS NOT NULL
    UNION ALL SELECT coverFileId, 8 FROM person WHERE coverFileId IS NOT NULL
),
roleBits AS (SELECT fileId, max(roles & 1) | max(roles & 2) | max(roles & 4) | max(roles & 8) AS roles
             FROM r WHERE fileId IS NOT NULL GROUP BY fileId),
albumSeen AS (SELECT albumItem.fileId AS fileId, max(cacheAlbumOpened.openedAt) AS openedAt FROM cacheAlbumOpened
              JOIN albumItem ON albumItem.albumId = cacheAlbumOpened.albumId
              WHERE cacheAlbumOpened.openedAt >= ? GROUP BY albumItem.fileId)
SELECT m.fileId, m.etag, m.timestamp, m.isFavorite, m.kind, m.size, a.openedAt, v.viewedAt, coalesce(v.count, 0),
       coalesce(rb.roles, 0)
FROM media m
LEFT JOIN recentlyViewed v ON v.fileId = m.fileId
LEFT JOIN roleBits rb ON rb.fileId = m.fileId
LEFT JOIN albumSeen a ON a.fileId = m.fileId
WHERE %1 AND (m.timestamp >= ? OR m.isFavorite = 1 OR a.openedAt IS NOT NULL OR v.viewedAt >= ? OR rb.fileId IS NOT NULL
              OR strftime('%m%d', m.timestamp, 'unixepoch', 'localtime') IN (%2))
)SQL").arg(QString::fromUtf16(visible), days.join(u','));
    auto statement = m_db.prepare(sql);
    statement.bindAll({albumStart, recentStart, viewedStart});
    std::vector<SO::Candidate> result;
    while (statement.step()) {
        SO::Candidate candidate;
        candidate.fileId = statement.int64(0);
        candidate.etag = statement.text(1);
        if (!statement.isNull(2))
            candidate.importance.timestamp = qint64(statement.real(2));
        candidate.importance.isFavorite = statement.boolean(3);
        candidate.isVideo = statement.text(4) == u"video";
        candidate.size = statement.int64(5);
        if (!statement.isNull(6))
            candidate.importance.albumViewedAt = qint64(statement.real(6));
        if (!statement.isNull(7))
            candidate.importance.viewedAt = qint64(statement.real(7));
        candidate.importance.viewCount = statement.integer(8);
        candidate.importance.roles = statement.integer(9);
        result.push_back(std::move(candidate));
    }
    return result;
}

QHash<FileId, QString> SmartOfflineStore::present(const QList<FileId> &fileIds)
{
    QHash<FileId, QString> result;
    for (qsizetype start = 0; start < fileIds.size(); start += 5000) {
        auto statement = m_db.prepare(u"SELECT m.fileId, m.etag FROM media m WHERE m.fileId IN ("_s + idList(fileIds.mid(start, 5000)) +
                                      u") AND "_s + QString::fromUtf16(visible));
        while (statement.step())
            result.insert(statement.int64(0), statement.text(1));
    }
    return result;
}

std::vector<SmartOfflineStore::Row> SmartOfflineStore::kept()
{
    std::vector<Row> rows;
    auto statement = m_db.prepare(u"SELECT fileId, etag, quality, localPath, bytes, keptAt, reason FROM smartOfflineFile"_s);
    while (statement.step()) {
        rows.push_back({statement.int64(0), statement.text(1), SO::qualityFromString(statement.text(2)), statement.text(3),
                        statement.int64(4), statement.real(5), SO::reasonFromString(statement.text(6))});
    }
    return rows;
}

void SmartOfflineStore::insert(const Row &row)
{
    m_db.scalar(u"INSERT OR REPLACE INTO smartOfflineFile(fileId, etag, quality, localPath, bytes, keptAt, reason) "
                u"VALUES (?, ?, ?, ?, ?, ?, ?)"_s,
                {row.fileId, row.etag, SO::toString(row.quality), row.localPath, row.bytes, row.keptAt, SO::toString(row.reason)});
}

void SmartOfflineStore::updateReasons(const QHash<FileId, SO::Reason> &reasons)
{
    if (reasons.isEmpty())
        return;
    m_db.transaction([&] {
        auto statement = m_db.prepare(u"UPDATE smartOfflineFile SET reason = ? WHERE fileId = ? AND reason != ?"_s);
        for (auto it = reasons.cbegin(); it != reasons.cend(); ++it) {
            statement.reset();
            statement.bindAll({SO::toString(it.value()), it.key(), SO::toString(it.value())});
            statement.run();
        }
    });
}

void SmartOfflineStore::remove(const QList<FileId> &fileIds)
{
    for (qsizetype start = 0; start < fileIds.size(); start += 5000)
        m_db.exec(u"DELETE FROM smartOfflineFile WHERE fileId IN ("_s + idList(fileIds.mid(start, 5000)) + u')');
}

void SmartOfflineStore::removeAll()
{
    m_db.exec(u"DELETE FROM smartOfflineFile"_s);
}

SmartOfflineStore::Summary SmartOfflineStore::summary()
{
    Summary result;
    auto statement = m_db.prepare(u"SELECT reason, count(*), coalesce(sum(bytes), 0) FROM smartOfflineFile GROUP BY reason"_s);
    while (statement.step()) {
        const int count = statement.integer(1);
        result.count += count;
        result.bytes += statement.int64(2);
        const auto reason = SO::reasonFromString(statement.text(0));
        if (reason == SO::Reason::Favorite)
            result.favorites = count;
        else if (reason == SO::Reason::OnThisDay)
            result.onThisDay = count;
    }
    if (const auto since = m_db.scalar(u"SELECT min(m.timestamp) FROM media m JOIN smartOfflineFile k ON k.fileId = m.fileId "
                                       u"WHERE k.reason = 'recent'"_s);
        since && !since->isNull())
        result.recentSince = since->toDouble();
    if (const auto albums = m_db.scalar(u"SELECT count(DISTINCT albumItem.albumId) FROM albumItem JOIN smartOfflineFile k "
                                        u"ON k.fileId = albumItem.fileId AND k.reason = 'album'"_s))
        result.albums = albums->toInt();
    return result;
}

} // namespace ncp::store
