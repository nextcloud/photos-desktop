// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "UploadQueueStore.h"

#include <QDateTime>

using namespace Qt::StringLiterals;

namespace ncp::store {

void UploadQueueStore::createTables(Database &db)
{
    db.exec(u"CREATE TABLE IF NOT EXISTS uploadJob ("
            u"id INTEGER PRIMARY KEY AUTOINCREMENT, localPath TEXT NOT NULL, name TEXT NOT NULL, folder TEXT NOT NULL, "
            u"albumId TEXT, albumTitle TEXT, size INTEGER NOT NULL DEFAULT 0, state TEXT NOT NULL DEFAULT 'waiting', "
            u"lastError TEXT, createdAt REAL NOT NULL)"_s);
}

void UploadQueueStore::add(std::vector<Row> &rows)
{
    if (rows.empty())
        return;
    const double now = double(QDateTime::currentMSecsSinceEpoch()) / 1000.0;
    m_db.transaction([&] {
        auto insert = m_db.prepare(u"INSERT INTO uploadJob(localPath, name, folder, albumId, albumTitle, size, state, "
                                   u"lastError, createdAt) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)"_s);
        for (auto &row : rows) {
            insert.reset();
            insert.bindAll({row.localPath, row.name, row.folder, sqlNullable(row.albumId), sqlNullable(row.albumTitle),
                            row.size, row.failed ? u"failed"_s : u"waiting"_s, sqlNullable(row.error), now});
            insert.run();
            row.id = m_db.lastInsertRowId();
        }
    });
}

std::vector<UploadQueueStore::Row> UploadQueueStore::all()
{
    std::vector<Row> rows;
    auto statement = m_db.prepare(
        u"SELECT id, localPath, name, folder, albumId, albumTitle, size, state, lastError FROM uploadJob ORDER BY id"_s);
    while (statement.step()) {
        Row row;
        row.id = statement.int64(0);
        row.localPath = statement.text(1);
        row.name = statement.text(2);
        row.folder = statement.text(3);
        row.albumId = statement.text(4);
        row.albumTitle = statement.text(5);
        row.size = statement.int64(6);
        row.failed = statement.text(7) == u"failed";
        row.error = statement.text(8);
        rows.push_back(std::move(row));
    }
    return rows;
}

void UploadQueueStore::setFailed(qint64 id, const QString &error)
{
    m_db.run(u"UPDATE uploadJob SET state = 'failed', lastError = ? WHERE id = ?"_s, {error, id});
}

void UploadQueueStore::setWaiting(qint64 id)
{
    m_db.run(u"UPDATE uploadJob SET state = 'waiting', lastError = NULL WHERE id = ?"_s, {id});
}

void UploadQueueStore::remove(const QList<qint64> &ids)
{
    for (qsizetype start = 0; start < ids.size(); start += 500)
        m_db.exec(u"DELETE FROM uploadJob WHERE id IN ("_s + idList(ids.mid(start, 500)) + u')');
}

} // namespace ncp::store
