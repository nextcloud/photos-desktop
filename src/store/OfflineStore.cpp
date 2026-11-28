// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "OfflineStore.h"

#include <QDateTime>

using namespace Qt::StringLiterals;

namespace ncp::store::Offline {

QString albumPinId(const QString &albumId)
{
    return u"album:"_s + albumId;
}

QString placePinId(const QString &place)
{
    return u"place:"_s + place;
}

/// The files of one pin: `SELECT fileId …` with the pin id bound as ?1 (`substr` drops the kind prefix).
static QString filesOfPin(const QString &kind)
{
    if (kind == u"album")
        return u"SELECT fileId FROM albumItem WHERE albumId = substr(?1, 7)"_s;
    if (kind == u"place")
        return u"SELECT fileId FROM placeItem WHERE place = substr(?1, 7)"_s;
    return u"SELECT fileId FROM offlinePinItem WHERE pinId = ?1"_s;
}

void pin(AccountStore &store, const QString &id, const QString &title, const QList<FileId> &items)
{
    auto &db = store.db();
    db.transaction([&] {
        db.run(u"INSERT OR REPLACE INTO offlinePin(id, title, createdAt) VALUES (?, ?, ?)"_s,
               {id, title, double(QDateTime::currentSecsSinceEpoch())});
        if (!items.isEmpty()) {
            auto insert = db.prepare(u"INSERT OR IGNORE INTO offlinePinItem(pinId, fileId) VALUES (?, ?)"_s);
            for (const auto fileId : items) {
                insert.reset();
                insert.bindAll({id, fileId});
                insert.run();
            }
        }
    });
}

void unpin(AccountStore &store, const QString &id)
{
    auto &db = store.db();
    db.transaction([&] {
        db.run(u"DELETE FROM offlinePin WHERE id = ?"_s, {id});
        db.run(u"DELETE FROM offlinePinItem WHERE pinId = ?"_s, {id});
    });
}

bool isPinned(AccountStore &store, const QString &id)
{
    return store.db().scalar(u"SELECT 1 FROM offlinePin WHERE id = ?"_s, {id}).has_value();
}

QStringList pinIds(AccountStore &store)
{
    QStringList ids;
    auto statement = store.db().prepare(u"SELECT id FROM offlinePin ORDER BY createdAt"_s);
    while (statement.step())
        ids << statement.text(0);
    return ids;
}

std::vector<Pin> pins(AccountStore &store)
{
    std::vector<Pin> result;
    auto statement = store.db().prepare(u"SELECT id, title, createdAt FROM offlinePin ORDER BY createdAt"_s);
    while (statement.step()) {
        Pin pin;
        pin.id = statement.text(0);
        pin.title = statement.text(1);
        pin.createdAt = statement.real(2);
        auto stats = store.db().prepare(u"SELECT count(*), count(o.fileId), coalesce(sum(o.bytes), 0) FROM ("_s +
                                        filesOfPin(pin.kind()) +
                                        u") w LEFT JOIN offlineFile o ON o.fileId = w.fileId"_s);
        stats.bind(1, pin.id);
        if (stats.step()) {
            pin.wanted = stats.integer(0);
            pin.kept = stats.integer(1);
            pin.bytes = stats.int64(2);
        }
        result.push_back(std::move(pin));
    }
    return result;
}

bool allPinnedContentKnown(AccountStore &store)
{
    // Albums whose content was never read, and places without any photo row (never read either).
    return !store.db()
                .scalar(u"SELECT 1 FROM offlinePin p LEFT JOIN album a ON a.id = substr(p.id, 7) "
                        u"WHERE p.id LIKE 'album:%' AND a.contentFetchedAt IS NULL "
                        u"UNION ALL SELECT 1 FROM offlinePin p WHERE p.id LIKE 'place:%' "
                        u"AND NOT EXISTS (SELECT 1 FROM placeItem i WHERE i.place = substr(p.id, 7)) LIMIT 1"_s)
                .has_value();
}

QSet<FileId> wantedFiles(AccountStore &store)
{
    QSet<FileId> ids;
    auto statement = store.db().prepare(
        u"SELECT fileId FROM albumItem WHERE albumId IN (SELECT substr(id, 7) FROM offlinePin WHERE id LIKE 'album:%') "
        u"UNION SELECT fileId FROM placeItem WHERE place IN (SELECT substr(id, 7) FROM offlinePin WHERE id LIKE 'place:%') "
        u"UNION SELECT fileId FROM offlinePinItem WHERE pinId IN (SELECT id FROM offlinePin)"_s);
    while (statement.step())
        ids.insert(statement.int64(0));
    return ids;
}

static File readFile(const Statement &s)
{
    return {s.int64(0), s.text(1), s.text(2), s.int64(3), s.real(4)};
}

std::optional<File> file(AccountStore &store, FileId fileId)
{
    auto statement =
        store.db().prepare(u"SELECT fileId, etag, localPath, bytes, downloadedAt FROM offlineFile WHERE fileId = ?"_s);
    statement.bind(1, fileId);
    if (!statement.step())
        return std::nullopt;
    return readFile(statement);
}

std::vector<File> files(AccountStore &store)
{
    std::vector<File> result;
    auto statement = store.db().prepare(u"SELECT fileId, etag, localPath, bytes, downloadedAt FROM offlineFile"_s);
    while (statement.step())
        result.push_back(readFile(statement));
    return result;
}

QSet<FileId> fileIds(AccountStore &store)
{
    QSet<FileId> ids;
    auto statement = store.db().prepare(u"SELECT fileId FROM offlineFile"_s);
    while (statement.step())
        ids.insert(statement.int64(0));
    return ids;
}

void putFile(AccountStore &store, const File &file)
{
    store.db().run(u"INSERT OR REPLACE INTO offlineFile(fileId, etag, localPath, bytes, downloadedAt) VALUES (?,?,?,?,?)"_s,
                   {file.fileId, file.etag, file.localPath, file.bytes, file.downloadedAt});
}

void removeFiles(AccountStore &store, const QList<FileId> &fileIds)
{
    if (fileIds.isEmpty())
        return;
    for (qsizetype start = 0; start < fileIds.size(); start += 500)
        store.db().run(u"DELETE FROM offlineFile WHERE fileId IN ("_s + idList(fileIds.mid(start, 500)) + u')');
}

Totals totals(AccountStore &store)
{
    Totals totals;
    auto statement = store.db().prepare(u"SELECT count(*), coalesce(sum(bytes), 0) FROM offlineFile"_s);
    if (statement.step()) {
        totals.files = statement.integer(0);
        totals.bytes = statement.int64(1);
    }
    return totals;
}

void removeAll(AccountStore &store)
{
    auto &db = store.db();
    db.transaction([&] {
        db.exec(u"DELETE FROM offlinePin"_s);
        db.exec(u"DELETE FROM offlinePinItem"_s);
        db.exec(u"DELETE FROM offlineFile"_s);
    });
}

} // namespace ncp::store::Offline
