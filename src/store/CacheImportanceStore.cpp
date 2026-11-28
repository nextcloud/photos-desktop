// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosStore/Queries/CacheImportanceStore.swift.

#include "CacheImportanceStore.h"
#include "domain/CacheImportance.h"

#include <algorithm>
#include <unordered_map>

using namespace Qt::StringLiterals;

namespace ncp::store {

void CacheImportanceStore::createTables(Database &db)
{
    db.exec(u"ALTER TABLE recentlyViewed ADD COLUMN count INTEGER NOT NULL DEFAULT 1"_s);
    db.exec(u"CREATE INDEX IF NOT EXISTS recentlyViewed_viewedAt ON recentlyViewed(viewedAt)"_s);
    db.exec(u"CREATE TABLE IF NOT EXISTS cacheRole (fileId INTEGER PRIMARY KEY, roles INTEGER NOT NULL)"_s);
    db.exec(u"CREATE TABLE IF NOT EXISTS cacheAlbumOpened (albumId TEXT PRIMARY KEY, openedAt REAL NOT NULL)"_s);
}

void CacheImportanceStore::noteViewed(FileId fileId, const QDateTime &at)
{
    m_db.transaction([&] {
        m_db.run(u"INSERT INTO recentlyViewed(fileId, viewedAt, count) VALUES (?, ?, 1) "
                 u"ON CONFLICT(fileId) DO UPDATE SET viewedAt = excluded.viewedAt, count = count + 1"_s,
                 {fileId, double(at.toSecsSinceEpoch())});
        m_db.run(u"DELETE FROM recentlyViewed WHERE fileId NOT IN "
                 u"(SELECT fileId FROM recentlyViewed ORDER BY viewedAt DESC LIMIT ?)"_s,
                 {qint64(viewedBound)});
    });
}

void CacheImportanceStore::noteAlbumOpened(const QString &albumId, const QDateTime &at)
{
    m_db.run(u"INSERT OR REPLACE INTO cacheAlbumOpened(albumId, openedAt) VALUES (?, ?)"_s, {albumId, double(at.toSecsSinceEpoch())});
}

QList<FileId> CacheImportanceStore::filesWithRole(int role)
{
    QList<FileId> result;
    auto statement = m_db.prepare(u"SELECT fileId FROM cacheRole WHERE roles & ? != 0 ORDER BY fileId"_s);
    statement.bind(1, qint64(role));
    while (statement.step())
        result.append(statement.int64(0));
    return result;
}

void CacheImportanceStore::setRole(int role, const QList<FileId> &fileIds)
{
    QList<FileId> wanted = fileIds;
    std::sort(wanted.begin(), wanted.end());
    wanted.erase(std::unique(wanted.begin(), wanted.end()), wanted.end());
    if (filesWithRole(role) == wanted)
        return;
    m_db.transaction([&] {
        m_db.run(u"UPDATE cacheRole SET roles = roles & ~? WHERE roles & ? != 0"_s, {qint64(role), qint64(role)});
        for (const FileId id : std::as_const(wanted))
            m_db.run(u"INSERT INTO cacheRole(fileId, roles) VALUES (?, ?) ON CONFLICT(fileId) DO UPDATE SET roles = roles | excluded.roles"_s,
                     {id, qint64(role)});
        m_db.run(u"DELETE FROM cacheRole WHERE roles = 0"_s);
    });
}

int CacheImportanceStore::viewCount(FileId fileId)
{
    return m_db.scalar(u"SELECT count FROM recentlyViewed WHERE fileId = ?"_s, {fileId}).value_or(QVariant(0)).toInt();
}

QHash<FileId, quint8> CacheImportanceStore::tiers(const QDateTime &now)
{
    using domain::CacheImportance::Signals;
    std::unordered_map<FileId, Signals> signalsById;
    signalsById.reserve(1024);
    const auto signalsOf = [&](FileId id) -> Signals & { return signalsById[id]; };

    // Every photo: its date (on this day, recent) and whether it is a favourite. One pass over the index.
    {
        auto statement = m_db.prepare(u"SELECT fileId, timestamp, isFavorite FROM media WHERE isLivePhotoVideo = 0"_s);
        while (statement.step()) {
            Signals &s = signalsOf(statement.int64(0));
            if (!statement.isNull(1))
                s.timestamp = qint64(statement.real(1));
            s.isFavorite = statement.boolean(2);
        }
    }
    {
        auto statement = m_db.prepare(u"SELECT fileId, viewedAt, count FROM recentlyViewed"_s);
        while (statement.step()) {
            Signals &s = signalsOf(statement.int64(0));
            s.viewedAt = qint64(statement.real(1));
            s.viewCount = statement.integer(2);
        }
    }
    {
        const double since = double(now.toSecsSinceEpoch()) - domain::CacheImportance::albumWindowDays * 86'400;
        auto statement = m_db.prepare(u"SELECT albumItem.fileId, max(cacheAlbumOpened.openedAt) FROM cacheAlbumOpened "
                                      u"JOIN albumItem ON albumItem.albumId = cacheAlbumOpened.albumId "
                                      u"WHERE cacheAlbumOpened.openedAt >= ? GROUP BY albumItem.fileId"_s);
        statement.bind(1, since);
        while (statement.step())
            signalsOf(statement.int64(0)).albumViewedAt = qint64(statement.real(1));
    }
    {
        auto statement = m_db.prepare(QString::fromUtf16(uR"SQL(
SELECT fileId, roles FROM cacheRole
UNION ALL SELECT coverFileId, 1 FROM album WHERE coverFileId IS NOT NULL
UNION ALL SELECT lastPhotoFileId, 1 FROM album WHERE coverFileId IS NULL AND lastPhotoFileId IS NOT NULL
UNION ALL SELECT coverFileId, 1 FROM place WHERE coverFileId IS NOT NULL
UNION ALL SELECT coverFileId, 1 FROM tag WHERE coverFileId IS NOT NULL
UNION ALL SELECT coverFileId, 8 FROM person WHERE coverFileId IS NOT NULL
)SQL"));
        while (statement.step())
            signalsOf(statement.int64(0)).roles |= statement.integer(1);
    }

    QHash<FileId, quint8> result;
    result.reserve(qsizetype(signalsById.size() / 4));
    const domain::CacheImportance::Scorer scorer(now);
    for (const auto &[id, s] : signalsById) {
        const auto scored = scorer(s);
        if (const quint8 tier = domain::CacheImportance::tier(scored.score); tier > 0)
            result.insert(id, tier);
    }
    return result;
}

} // namespace ncp::store
