// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "IndexQueries.h"

#include "Outbox.h"

using namespace Qt::StringLiterals;

namespace ncp::store::IndexQueries {

QHash<QString, QSet<QString>> namesInFolders(Database &db, const QSet<QString> &folders)
{
    QHash<QString, QSet<QString>> existing;
    for (const auto &folder : folders) {
        const QString prefix = folder == u"/" ? folder : folder + u'/';
        auto s = db.prepare(
            u"SELECT name FROM media WHERE substr(path, 1, ?) = ? AND instr(substr(path, ? + 1), '/') = 0"_s);
        s.bindAll({qint64(prefix.size()), prefix, qint64(prefix.size())});
        while (s.step())
            existing[folder].insert(s.text(0));
    }
    return existing;
}

void queueRename(AccountStore &store, const MediaItem &item, const QString &destination)
{
    PendingOperation op;
    op.kind = PendingOperation::Kind::Move;
    op.fileId = item.fileId;
    op.path = item.path;
    op.etag = item.etag;
    op.payload[u"destination"_s] = destination;
    OutboxQueue::enqueue(store, op);
    store.db().run(u"UPDATE media SET name = ? WHERE fileId = ?"_s, {destination.section(u'/', -1), item.fileId});
}

QList<FileId> recentLocatedIds(Database &db, int limit)
{
    auto s =
        db.prepare(u"SELECT fileId FROM media WHERE latitude IS NOT NULL AND longitude IS NOT NULL AND isArchived = 0 "
                   u"AND isLivePhotoVideo = 0 AND NOT (latitude = 0 AND longitude = 0) "
                   u"ORDER BY coalesce(capturedAt, modifiedAt) DESC LIMIT ?"_s);
    s.bind(1, qint64(limit));
    QList<FileId> recent;
    while (s.step())
        recent.append(s.int64(0));
    return recent;
}

QStringList knownFolders(Database &db, int limit)
{
    QStringList folders;
    auto s = db.prepare(
        u"SELECT DISTINCT rtrim(path, replace(path, '/', '')) AS folder FROM media WHERE mountType = '' ORDER BY folder LIMIT ?"_s);
    s.bind(1, qint64(limit));
    while (s.step()) {
        QString folder = s.text(0);
        if (folder.size() > 1 && folder.endsWith(u'/'))
            folder.chop(1);
        folders.append(folder);
    }
    return folders;
}

std::optional<QString> ownAlbumId(Database &db, const QString &title)
{
    const auto existing =
        db.scalar(u"SELECT id FROM album WHERE kind = 'own' AND lower(title) = ?"_s, {title.toLower()});
    if (!existing)
        return std::nullopt;
    return existing->toString();
}

} // namespace ncp::store::IndexQueries
