// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Outbox.h"

#include "DiscoverStore.h"
#include "net/LabelsApi.h"
#include "domain/Sharing.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLoggingCategory>

#include <cmath>

Q_LOGGING_CATEGORY(lcOutbox, "ncp.outbox")

using namespace Qt::StringLiterals;

namespace ncp::store {

using net::NetworkError;

static double now()
{
    return double(QDateTime::currentMSecsSinceEpoch()) / 1000.0;
}

QString PendingOperation::kindName(Kind kind)
{
    switch (kind) {
    case Kind::Favorite:
        return u"favorite"_s;
    case Kind::Delete:
        return u"delete"_s;
    case Kind::Move:
        return u"move"_s;
    case Kind::AlbumAdd:
        return u"albumAdd"_s;
    case Kind::AlbumRemove:
        return u"albumRemove"_s;
    case Kind::AlbumCreate:
        return u"albumCreate"_s;
    case Kind::AlbumDelete:
        return u"albumDelete"_s;
    case Kind::AlbumRename:
        return u"albumRename"_s;
    case Kind::AlbumUpdate:
        return u"albumUpdate"_s;
    // Tags (discover)
    case Kind::TagAssign:
        return u"tagAssign"_s;
    case Kind::TagUnassign:
        return u"tagUnassign"_s;
    case Kind::AlbumCollaborators:
        return u"albumCollaborators"_s;
    }
    return {};
}

std::optional<PendingOperation::Kind> PendingOperation::kindFromName(const QString &name)
{
    for (int k = 0; k <= int(Kind::Last_); ++k) {
        if (kindName(Kind(k)) == name)
            return Kind(k);
    }
    return std::nullopt;
}

/// share-offline: collaborators as stored in an operation's payload (`[{id, label, type}]`).
QList<Collaborator> collaboratorsFromJson(const QJsonArray &array)
{
    QList<Collaborator> result;
    for (const auto &value : array) {
        const auto o = value.toObject();
        result.append({o.value(u"id").toString(), o.value(u"label").toString(), Collaborator::Kind(o.value(u"type").toInt())});
    }
    return result;
}

QJsonArray collaboratorsToJson(const QList<Collaborator> &collaborators)
{
    QJsonArray array;
    for (const auto &c : collaborators)
        array.append(QJsonObject{{u"id"_s, c.id}, {u"label"_s, c.label}, {u"type"_s, int(c.type)}});
    return array;
}

namespace OutboxQueue {

void enqueue(AccountStore &store, const PendingOperation &op)
{
    auto &db = store.db();
    db.transaction([&] {
        // Optimistic change (SPEC §5.4.5).
        using K = PendingOperation::Kind;
        const QString albumId = op.payload.value(u"albumId").toString();
        switch (op.kind) {
        case K::Favorite:
            store.setFavorite({op.fileId}, op.payload.value(u"favorite").toBool());
            break;
        case K::Delete:
            store.removeItems({op.fileId});
            break;
        case K::Move: {
            const auto destination = op.payload.value(u"destination").toString();
            store.updatePath(op.fileId, destination);
            break;
        }
        case K::AlbumAdd: {
            if (auto item = store.anyItem(op.fileId)) {
                store.addAlbumItems(albumId, {{*item, QString::number(op.fileId) + u'-' + item->name, u"user"_s, item->path}});
                db.run(u"UPDATE album SET itemCount = itemCount + 1 WHERE id = ?"_s, {albumId});
            }
            break;
        }
        case K::AlbumRemove:
            store.removeAlbumItems(albumId, {op.fileId});
            db.run(u"UPDATE album SET itemCount = max(0, itemCount - 1) WHERE id = ?"_s, {albumId});
            break;
        case K::AlbumCreate: {
            Album album;
            album.name = op.payload.value(u"name").toString();
            album.title = album.name;
            album.location = op.payload.value(u"location").toString();
            db.run(u"INSERT OR IGNORE INTO album(id, kind, name, title, location, itemCount, lastModified) "
                   u"VALUES (?, 'own', ?, ?, ?, 0, ?)"_s,
                   {album.id(), album.name, album.title, album.location, now()});
            break;
        }
        case K::AlbumDelete:
            store.removeAlbum(albumId);
            break;
        case K::AlbumRename: {
            const auto newName = op.payload.value(u"newName").toString();
            db.run(u"UPDATE album SET id = ?, name = ?, title = ? WHERE id = ?"_s,
                   {u"own:"_s + newName, newName, newName, albumId});
            db.run(u"UPDATE albumItem SET albumId = ? WHERE albumId = ?"_s, {u"own:"_s + newName, albumId});
            break;
        }
        case K::AlbumUpdate:
            if (op.payload.contains(u"location"))
                db.run(u"UPDATE album SET location = ? WHERE id = ?"_s, {op.payload.value(u"location").toString(), albumId});
            if (op.payload.contains(u"description"))
                db.run(u"UPDATE album SET albumDescription = ? WHERE id = ?"_s,
                       {op.payload.value(u"description").toString(), albumId});
            if (op.payload.contains(u"cover"))
                db.run(u"UPDATE album SET coverFileId = ? WHERE id = ?"_s,
                       {qint64(op.payload.value(u"cover").toInteger()), albumId});
            break;
        // Tags (discover): the membership changes at once, so tag pages and search follow.
        case K::TagAssign:
            DiscoverStore(store).addTagMember(op.payload.value(u"tagId").toInteger(), op.fileId);
            break;
        case K::TagUnassign:
            DiscoverStore(store).removeTagMember(op.payload.value(u"tagId").toInteger(), op.fileId);
            break;
        case K::AlbumCollaborators:
            // share-offline: the list the user wants, until the server's list (with the link token) is read back.
            db.run(u"UPDATE album SET collaborators = ? WHERE id = ?"_s,
                   {QString::fromUtf8(QJsonDocument(op.payload.value(u"desired").toArray()).toJson(QJsonDocument::Compact)),
                    albumId});
            break;
        }
        QJsonObject payload = op.payload;
        payload[u"path"_s] = op.path;
        db.run(u"INSERT INTO operation(kind, payload, fileId, etag, state, createdAt) VALUES (?, ?, ?, ?, 'pending', ?)"_s,
               {PendingOperation::kindName(op.kind), QString::fromUtf8(QJsonDocument(payload).toJson(QJsonDocument::Compact)),
                op.fileId ? SqlValue(op.fileId) : SqlValue(nullptr), sqlNullable(op.etag), now()});
    });
}

int failedCount(AccountStore &store)
{
    return store.db().scalar(u"SELECT count(*) FROM operation WHERE state = 'failed'"_s).value_or(0).toInt();
}

} // namespace OutboxQueue

Outbox::Outbox(QString databasePath, net::ServerConnection connection)
    : m_databasePath(std::move(databasePath))
    , m_connection(std::move(connection))
    , m_cancel(std::make_shared<net::CancelToken>())
{
}

AccountStore &Outbox::store()
{
    if (!m_store)
        m_store = std::make_unique<AccountStore>(m_databasePath);
    return *m_store;
}

void Outbox::schedule(double seconds)
{
    if (!m_timer) {
        m_timer = new QTimer(this);
        m_timer->setSingleShot(true);
        connect(m_timer, &QTimer::timeout, this, &Outbox::run);
    }
    m_timer->start(int(std::max(0.5, seconds) * 1000));
}

void Outbox::report()
{
    const int pending =
        store().db().scalar(u"SELECT count(*) FROM operation WHERE state = 'pending'"_s).value_or(0).toInt();
    const int failed = OutboxQueue::failedCount(store());
    const QString lastError = store()
                                  .db()
                                  .scalar(u"SELECT lastError FROM operation WHERE state = 'failed' ORDER BY id DESC LIMIT 1"_s)
                                  .value_or(QVariant())
                                  .toString();
    Q_EMIT stateChanged(pending, failed, lastError);
}

void Outbox::run()
{
    if (m_running) {
        m_again = true;
        return;
    }
    if (now() < m_backoffUntil) {
        schedule(m_backoffUntil - now());
        return;
    }
    m_running = true;
    m_cancel->reset();
    try {
        do {
            m_again = false;
            while (!m_cancel->isCancelled()) {
                // The oldest pending operation that is due and whose file has no older pending operation.
                // The statement is finished before the request and the writes after it: a read transaction left open
                // here makes those writes fail with "database is locked" once another connection (sync, uploads) has
                // committed meanwhile (WAL snapshot; fix from feat/qt-upload).
                Row row;
                std::optional<PendingOperation::Kind> kind;
                {
                    auto statement = store().db().prepare(
                        u"SELECT o.id, o.kind, o.payload, o.fileId, o.etag, o.attempts, o.lockedAttempts FROM operation o "
                        u"WHERE o.state = 'pending' AND (o.nextAttemptAt IS NULL OR o.nextAttemptAt <= ?) "
                        u"AND NOT EXISTS (SELECT 1 FROM operation e WHERE e.state = 'pending' AND e.fileId = o.fileId "
                        u"AND e.fileId IS NOT NULL AND e.id < o.id) ORDER BY o.id LIMIT 1"_s);
                    statement.bind(1, now());
                    if (!statement.step())
                        break;
                    row.id = statement.int64(0);
                    kind = PendingOperation::kindFromName(statement.text(1));
                    row.operation.payload = QJsonDocument::fromJson(statement.text(2).toUtf8()).object();
                    row.operation.fileId = statement.int64(3);
                    row.operation.etag = statement.text(4);
                    row.operation.path = row.operation.payload.value(u"path").toString();
                    row.attempts = statement.integer(5);
                    row.lockedAttempts = statement.integer(6);
                }
                if (!kind) {
                    finish(row.id);
                    continue;
                }
                row.operation.kind = *kind;
                try {
                    execute(row.operation);
                    finish(row.id);
                    m_backoffStep = 0;
                } catch (const NetworkError &error) {
                    using EK = NetworkError::Kind;
                    if (error.kind() == EK::Cancelled)
                        break;
                    if (error.kind() == EK::Unauthorized) {
                        Q_EMIT unauthorized();
                        break;
                    }
                    if (error.kind() == EK::Locked) {
                        // Holds back only this file; given up after 8 answers of 423.
                        const int locked = row.lockedAttempts + 1;
                        if (locked >= 8) {
                            store().db().run(u"UPDATE operation SET state = 'failed', lastError = ? WHERE id = ?"_s,
                                             {error.description(), row.id});
                            undo(row.operation);
                        } else {
                            store().db().run(u"UPDATE operation SET lockedAttempts = ?, nextAttemptAt = ? WHERE id = ?"_s,
                                             {locked, now() + 30 * locked, row.id});
                        }
                        continue;
                    }
                    if (error.isTransient()) {
                        // A connection problem pauses the whole queue, up to an hour.
                        m_backoffStep = std::min(m_backoffStep + 1, 12);
                        const double delay = std::min(3600.0, std::pow(2.0, m_backoffStep));
                        m_backoffUntil = now() + delay;
                        store().db().run(u"UPDATE operation SET attempts = attempts + 1, lastError = ? WHERE id = ?"_s,
                                         {error.description(), row.id});
                        schedule(delay);
                        break;
                    }
                    // Refused for good: 403/404/409… The optimistic change is undone.
                    qCWarning(lcOutbox) << "operation failed:" << PendingOperation::kindName(row.operation.kind)
                                        << error.description();
                    store().db().run(u"UPDATE operation SET state = 'failed', attempts = attempts + 1, lastError = ? WHERE id = ?"_s,
                                     {error.description(), row.id});
                    undo(row.operation);
                }
            }
        } while (m_again && !m_cancel->isCancelled() && now() >= m_backoffUntil);
    } catch (const SqlError &error) {
        qCWarning(lcOutbox) << "database error:" << error.message();
    }
    m_running = false;
    report();
}

void Outbox::finish(qint64 id)
{
    store().db().run(u"DELETE FROM operation WHERE id = ?"_s, {id});
}

void Outbox::execute(const PendingOperation &op)
{
    const net::PhotosApi api(m_connection, m_cancel);
    using K = PendingOperation::Kind;
    const QString albumId = op.payload.value(u"albumId").toString();
    auto albumFor = [&](const QString &id) {
        Album album;
        album.kind = albumKindFromString(id.section(u':', 0, 0));
        album.name = id.section(u':', 1);
        return album;
    };
    // Deletes and moves address the file by path and ETag; when the path is outdated (412/404) the file is looked
    // up by its id, so a file moved meanwhile is found and another file at the old path is not touched.
    auto withCurrentPath = [&](const std::function<void(const QString &, const QString &)> &action) {
        try {
            action(op.path, op.etag);
        } catch (const NetworkError &error) {
            if (error.kind() != NetworkError::Kind::PreconditionFailed && error.kind() != NetworkError::Kind::NotFound)
                throw;
            const auto current = api.currentPath(op.fileId);
            if (!current)
                return; // gone already: done
            action(*current, QString());
        }
    };
    switch (op.kind) {
    case K::Favorite: {
        const bool favorite = op.payload.value(u"favorite").toBool();
        try {
            api.setFavorite(op.path, favorite);
        } catch (const NetworkError &error) {
            if (error.kind() != NetworkError::Kind::NotFound)
                throw;
            const auto current = api.currentPath(op.fileId);
            if (!current)
                throw;
            api.setFavorite(*current, favorite);
        }
        break;
    }
    case K::Delete:
        withCurrentPath([&](const QString &path, const QString &etag) { api.remove(path, etag); });
        Q_EMIT filesChanged();
        break;
    case K::Move: {
        const auto destination = op.payload.value(u"destination").toString();
        withCurrentPath([&](const QString &path, const QString &etag) { api.move(path, destination, etag); });
        Q_EMIT filesChanged();
        break;
    }
    case K::AlbumAdd:
        api.addToAlbum(albumFor(albumId), op.payload.value(u"userPath").toString(op.path));
        Q_EMIT albumChanged(albumId);
        break;
    case K::AlbumRemove: {
        const auto childName = op.payload.value(u"childName").toString();
        try {
            api.removeFromAlbum(albumFor(albumId), childName);
        } catch (const NetworkError &error) {
            if (error.kind() != NetworkError::Kind::NotFound)
                throw;
        }
        Q_EMIT albumChanged(albumId);
        break;
    }
    case K::AlbumCreate:
        try {
            api.createAlbum(op.payload.value(u"name").toString(), op.payload.value(u"location").toString());
        } catch (const NetworkError &error) {
            if (error.kind() != NetworkError::Kind::Conflict)
                throw; // exists already
        }
        Q_EMIT albumsChanged();
        break;
    case K::AlbumDelete:
        try {
            api.deleteAlbum(albumFor(albumId));
        } catch (const NetworkError &error) {
            if (error.kind() != NetworkError::Kind::NotFound)
                throw;
        }
        Q_EMIT albumsChanged();
        break;
    case K::AlbumRename:
        api.renameAlbum(albumFor(albumId), op.payload.value(u"newName").toString());
        Q_EMIT albumsChanged();
        break;
    case K::AlbumUpdate: {
        std::optional<QString> location, description;
        std::optional<FileId> cover;
        if (op.payload.contains(u"location"))
            location = op.payload.value(u"location").toString();
        if (op.payload.contains(u"description"))
            description = op.payload.value(u"description").toString();
        if (op.payload.contains(u"cover"))
            cover = op.payload.value(u"cover").toInteger();
        api.updateAlbum(albumFor(albumId), location, description, cover);
        Q_EMIT albumsChanged();
        break;
    }
    // Tags (discover)
    case K::TagAssign:
    case K::TagUnassign: {
        const net::LabelsApi labels(m_connection, m_cancel);
        net::TagInfo tag;
        tag.id = op.payload.value(u"tagId").toInteger();
        tag.name = op.payload.value(u"tagName").toString();
        tag.isUserVisible = op.payload.value(u"userVisible").toBool(true);
        tag.isUserAssignable = op.payload.value(u"userAssignable").toBool(true);
        tag.canAssign = op.payload.value(u"canAssign").toBool(true);
        if (op.kind == K::TagAssign)
            labels.assignTag(tag, op.fileId);
        else
            labels.unassignTag(tag.id, op.fileId);
        break;
    }
    case K::AlbumCollaborators: {
        // share-offline: only what the user added or removed is applied to the list the server has now, so a
        // collaborator someone added elsewhere in the meantime is not dropped (Apple SH-1).
        const Album album = albumFor(albumId);
        QList<Collaborator> current;
        for (const auto &listed : api.listAlbums(AlbumKind::Own, false)) {
            if (listed.name == album.name)
                current = listed.collaborators;
        }
        const auto merged = domain::Sharing::merge(collaboratorsFromJson(op.payload.value(u"base").toArray()),
                                                   collaboratorsFromJson(op.payload.value(u"desired").toArray()), current);
        api.setCollaborators(album, merged);
        Q_EMIT albumsChanged();
        break;
    }
    }
}

void Outbox::undo(const PendingOperation &op)
{
    // The next sync or collection refresh brings back the server's state of what the optimistic change touched.
    using K = PendingOperation::Kind;
    switch (op.kind) {
    case K::Favorite:
    case K::Delete:
    case K::Move:
        store().setSyncValue(u"reconcileOwed"_s, u"1"_s);
        Q_EMIT filesChanged();
        break;
    case K::AlbumAdd:
    case K::AlbumRemove:
        Q_EMIT albumChanged(op.payload.value(u"albumId").toString());
        break;
    // Tags (discover): the membership goes back to what it was.
    case K::TagAssign:
        DiscoverStore(store()).removeTagMember(op.payload.value(u"tagId").toInteger(), op.fileId);
        break;
    case K::TagUnassign:
        DiscoverStore(store()).addTagMember(op.payload.value(u"tagId").toInteger(), op.fileId);
        break;
    default:
        Q_EMIT albumsChanged();
    }
}

void Outbox::retryFailed()
{
    store().db().run(u"UPDATE operation SET state = 'pending', nextAttemptAt = NULL, lockedAttempts = 0 WHERE state = 'failed'"_s);
    m_backoffUntil = 0;
    run();
}

void Outbox::discardFailed()
{
    store().db().run(u"DELETE FROM operation WHERE state = 'failed'"_s);
    report();
    Q_EMIT filesChanged();
    Q_EMIT albumsChanged();
}

} // namespace ncp::store
