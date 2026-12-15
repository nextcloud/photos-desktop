// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Outbox.h"
#include "OutboxScheduler.h"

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

/// Seconds the queue waits after the outcome of an operation could not be written to the database.
static constexpr double databaseErrorPause = 30;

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
    case Kind::Metadata:
        return u"metadata"_s;
    case Kind::UserConfig:
        return u"userConfig"_s;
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

void applyOptimistic(AccountStore &store, const PendingOperation &op)
{
    auto &db = store.db();
    const auto inAlbum = [&] {
        return db
            .scalar(u"SELECT 1 FROM albumItem WHERE albumId = ? AND fileId = ?"_s,
                    {op.payload.value(u"albumId").toString(), op.fileId})
            .has_value();
    };
    // Optimistic change (SPEC §5.4.4).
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
        // The count follows the membership: applied a second time (Retry before the album was read again) it must
        // not count the photo twice.
        if (auto item = store.anyItem(op.fileId)) {
            const bool member = inAlbum();
            store.addAlbumItems(albumId,
                                {{*item, QString::number(op.fileId) + u'-' + item->name, u"user"_s, item->path}});
            if (!member)
                db.run(u"UPDATE album SET itemCount = itemCount + 1 WHERE id = ?"_s, {albumId});
        }
        break;
    }
    case K::AlbumRemove:
        if (inAlbum()) {
            store.removeAlbumItems(albumId, {op.fileId});
            db.run(u"UPDATE album SET itemCount = max(0, itemCount - 1) WHERE id = ?"_s, {albumId});
        }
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
            db.run(u"UPDATE album SET location = ? WHERE id = ?"_s,
                   {op.payload.value(u"location").toString(), albumId});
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
    case K::Metadata:
        // The place is the server's to compute again; it is cleared until the item is read back.
        if (op.payload.contains(u"capturedAt"))
            db.run(u"UPDATE media SET capturedAt = ? WHERE fileId = ?"_s,
                   {op.payload.value(u"capturedAt").toDouble(), op.fileId});
        if (op.payload.value(u"removeLocation").toBool())
            db.run(
                u"UPDATE media SET latitude = NULL, longitude = NULL, place = NULL, placeCountry = NULL WHERE fileId = ?"_s,
                {op.fileId});
        else if (op.payload.contains(u"latitude"))
            db.run(
                u"UPDATE media SET latitude = ?, longitude = ?, place = NULL, placeCountry = NULL WHERE fileId = ?"_s,
                {op.payload.value(u"latitude").toDouble(), op.payload.value(u"longitude").toDouble(), op.fileId});
        break;
    case K::UserConfig:
        break; // kept by the session (features.json), not in the database
    }
}

void enqueue(AccountStore &store, const PendingOperation &op)
{
    auto &db = store.db();
    db.transaction([&] {
        applyOptimistic(store, op);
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
    m_pool.setMaxThreadCount(OutboxScheduler::maxConcurrent);
    // HTTP clients are per thread; keep the pool's threads (and their connections) while the queue is busy.
    m_pool.setExpiryTimeout(60'000);
}

Outbox::~Outbox()
{
    m_cancel->cancel();
    m_pool.waitForDone();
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
    // Called at the end of every slot: a database that cannot be read (full disk, I/O error, locked for longer than
    // the busy timeout) must not end the thread with an exception.
    try {
        const int pending =
            store().db().scalar(u"SELECT count(*) FROM operation WHERE state = 'pending'"_s).value_or(0).toInt();
        const int failed = OutboxQueue::failedCount(store());
        const QString lastError =
            store()
                .db()
                .scalar(u"SELECT lastError FROM operation WHERE state = 'failed' ORDER BY id DESC LIMIT 1"_s)
                .value_or(QVariant())
                .toString();
        m_reportedPending = pending;
        m_reportedFailed = failed;
        Q_EMIT stateChanged(pending, failed, lastError);
    } catch (const SqlError &error) {
        reportDatabaseError(error);
    }
}

void Outbox::reportDatabaseError(const SqlError &error)
{
    qCWarning(lcOutbox) << "database error:" << error.message();
    Q_EMIT stateChanged(m_reportedPending, m_reportedFailed, error.message());
}

void Outbox::run()
{
    if (m_cancel->isCancelled())
        return;
    if (now() < m_backoffUntil) {
        schedule(m_backoffUntil - now());
        return;
    }
    try {
        // Every pending operation in order; the scheduler picks what may go now (SPEC §5.4.4).
        QList<OutboxScheduler::Entry> entries;
        QHash<qint64, Row> rows;
        std::optional<double> nextDue;
        const double time = now();
        QList<qint64> unknown;
        // The statement is finished before anything is written or sent: an open read transaction would make later
        // writes fail with "database is locked" once another connection has committed (WAL snapshot).
        {
            auto statement = store().db().prepare(
                u"SELECT id, kind, payload, fileId, etag, attempts, lockedAttempts, nextAttemptAt, serverErrors, "
                u"serverErrorSince FROM operation WHERE state = 'pending' ORDER BY id"_s);
            while (statement.step()) {
                Row row;
                row.id = statement.int64(0);
                const auto kind = PendingOperation::kindFromName(statement.text(1));
                if (!kind) {
                    unknown.append(row.id);
                    continue;
                }
                row.operation.kind = *kind;
                row.operation.payload = QJsonDocument::fromJson(statement.text(2).toUtf8()).object();
                row.operation.fileId = statement.isNull(3) ? 0 : statement.int64(3);
                row.operation.etag = statement.text(4);
                row.operation.path = row.operation.payload.value(u"path").toString();
                row.attempts = statement.integer(5);
                row.lockedAttempts = statement.integer(6);
                const auto nextAttempt = statement.optReal(7);
                row.serverErrors = statement.integer(8);
                row.serverErrorSince = statement.optReal(9);
                OutboxScheduler::Entry entry;
                entry.id = row.id;
                entry.fileId = row.operation.fileId;
                entry.due = !nextAttempt || *nextAttempt <= time;
                if (!entry.due && !m_inFlight.contains(row.id))
                    nextDue = std::min(nextDue.value_or(*nextAttempt), *nextAttempt);
                const QString albumId = row.operation.payload.value(u"albumId").toString();
                using K = PendingOperation::Kind;
                switch (row.operation.kind) {
                case K::AlbumCreate:
                    entry.albums = {u"own:"_s + row.operation.payload.value(u"name").toString()};
                    entry.albumStructural = true;
                    break;
                case K::AlbumRename:
                    entry.albums = {albumId, u"own:"_s + row.operation.payload.value(u"newName").toString()};
                    entry.albumStructural = true;
                    break;
                case K::AlbumDelete:
                case K::AlbumUpdate:
                case K::AlbumCollaborators: // share-offline
                    entry.albums = {albumId};
                    entry.albumStructural = true;
                    break;
                case K::AlbumAdd:
                case K::AlbumRemove:
                    entry.albums = {albumId};
                    break;
                case K::UserConfig:
                    // In order per key: the album ordering does it ("config:<key>" is no album id).
                    entry.albums = {u"config:"_s + row.operation.payload.value(u"key").toString()};
                    entry.albumStructural = true;
                    break;
                default:
                    break;
                }
                entries.append(entry);
                rows.insert(row.id, row);
            }
        }
        for (const qint64 id : unknown)
            finish(id); // written by a newer version or damaged: it must not stay in the queue for ever
        for (const qint64 id : OutboxScheduler::pick(entries, m_inFlight)) {
            const Row row = rows.value(id);
            m_inFlight.insert(id);
            qCDebug(lcOutbox) << "sending" << PendingOperation::kindName(row.operation.kind) << "in flight:" << m_inFlight.size();
            m_pool.start([this, row] {
                std::optional<NetworkError> error;
                QString other;
                try {
                    execute(row.operation);
                } catch (const NetworkError &e) {
                    error = e;
                } catch (const std::exception &e) {
                    other = QString::fromUtf8(e.what());
                }
                QMetaObject::invokeMethod(this, [this, row, error, other] { completed(row, error, other); }, Qt::QueuedConnection);
            });
        }
        // A file held back after 423 is tried again when its time comes.
        if (m_inFlight.isEmpty() && nextDue)
            schedule(*nextDue - now());
    } catch (const SqlError &error) {
        qCWarning(lcOutbox) << "database error:" << error.message();
    }
    report();
}

void Outbox::completed(const Row &row, const std::optional<NetworkError> &error, const QString &otherError)
{
    m_inFlight.remove(row.id);
    try {
        if (!error && otherError.isEmpty()) {
            finish(row.id);
            m_backoffStep = 0;
        } else if (!error) {
            qCWarning(lcOutbox) << "operation failed:" << PendingOperation::kindName(row.operation.kind) << otherError;
            store().db().run(u"UPDATE operation SET state = 'failed', attempts = attempts + 1, lastError = ? WHERE id = ?"_s,
                             {otherError, row.id});
            undo(row.operation);
        } else {
            using EK = NetworkError::Kind;
            if (error->kind() == EK::Cancelled) {
                report();
                return;
            }
            if (error->kind() == EK::Unauthorized) {
                Q_EMIT unauthorized();
                report();
                return;
            }
            if (error->kind() == EK::Locked) {
                // Holds back only this file; given up after 8 answers of 423.
                const int locked = row.lockedAttempts + 1;
                if (locked >= OutboxScheduler::maxLockedAttempts) {
                    store().db().run(u"UPDATE operation SET state = 'failed', lastError = ? WHERE id = ?"_s,
                                     {error->description(), row.id});
                    undo(row.operation);
                } else {
                    store().db().run(u"UPDATE operation SET lockedAttempts = ?, nextAttemptAt = ? WHERE id = ?"_s,
                                     {locked, now() + 30 * locked, row.id});
                }
            } else if (error->isTransient()) {
                // A connection problem pauses the whole queue, up to an hour (operations in flight finish).
                if (now() >= m_backoffUntil) {
                    m_backoffStep = std::min(m_backoffStep + 1, 12);
                    m_backoffUntil = now() + std::min(3600.0, std::pow(2.0, m_backoffStep));
                }
                // The server's own errors (5xx) are counted per operation: one that never gets through is given up and
                // undone like a refusal, so its optimistic change does not stay for ever. Offline, timeouts and
                // maintenance mode are not counted; those wait for as long as it takes.
                const bool serverError = error->kind() == EK::Http && error->status() >= 500;
                const int serverErrors = row.serverErrors + 1;
                const double since = row.serverErrorSince.value_or(now());
                if (serverError && OutboxScheduler::givesUpAfterServerErrors(serverErrors, since, now())) {
                    qCWarning(lcOutbox) << "operation given up after" << serverErrors
                                        << "server errors:" << PendingOperation::kindName(row.operation.kind)
                                        << error->description();
                    store().db().run(
                        u"UPDATE operation SET state = 'failed', attempts = attempts + 1, serverErrors = ?, "
                        u"lastError = ? WHERE id = ?"_s,
                        {serverErrors, error->description(), row.id});
                    undo(row.operation);
                } else if (serverError) {
                    store().db().run(
                        u"UPDATE operation SET attempts = attempts + 1, serverErrors = ?, serverErrorSince = ?, "
                        u"lastError = ? WHERE id = ?"_s,
                        {serverErrors, since, error->description(), row.id});
                } else {
                    store().db().run(u"UPDATE operation SET attempts = attempts + 1, lastError = ? WHERE id = ?"_s,
                                     {error->description(), row.id});
                }
            } else {
                // Refused for good: 403/404/409… The optimistic change is undone.
                qCWarning(lcOutbox) << "operation failed:" << PendingOperation::kindName(row.operation.kind)
                                    << error->description();
                store().db().run(u"UPDATE operation SET state = 'failed', attempts = attempts + 1, lastError = ? WHERE id = ?"_s,
                                 {error->description(), row.id});
                undo(row.operation);
            }
        }
    } catch (const SqlError &sqlError) {
        // The outcome could not be recorded (full disk, I/O error): the operation is still queued and would be sent
        // again at once, over and over. Wait a little before the queue goes on.
        qCWarning(lcOutbox) << "database error:" << sqlError.message();
        m_backoffUntil = std::max(m_backoffUntil, now() + databaseErrorPause);
    }
    run();
}

void Outbox::finish(qint64 id)
{
    store().db().run(u"DELETE FROM operation WHERE id = ?"_s, {id});
}

namespace {
struct Located
{
    QString path;
    QString etag; // without quotes, as in the index
};

/// Where a file is now and its current ETag, looked up by its id; `nullopt` when it is gone.
std::optional<Located> locate(const net::PhotosApi &api, FileId fileId)
{
    if (fileId == 0)
        return std::nullopt;
    dav::Search search;
    search.select = {dav::prop::fileId, dav::prop::etag};
    search.scopes = {{api.connection().filesHref(u"/"_s)}};
    search.condition = dav::Condition::eq(dav::prop::fileId, QString::number(fileId));
    for (const auto &resource : api.dav().search(search)) {
        if (resource.toInt64(dav::prop::fileId) != fileId)
            continue;
        if (auto path = api.connection().userPath(resource.href))
            return Located{*path, resource.string(dav::prop::etag).value_or(QString()).remove(u'"')};
    }
    return std::nullopt;
}
} // namespace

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
    // up by its id, so a file moved meanwhile is found and another file at the old path is not touched. A file still
    // at its path that answers 412 was changed on the server since it was read: the operation is refused (and the
    // local change undone), never sent again without the ETag. `destination` (a move): already there is done (the
    // answer to an earlier attempt was lost).
    auto withCurrentPath = [&](const std::function<void(const QString &, const QString &)> &action,
                               const QString &destination = {}) {
        try {
            action(op.path, op.etag);
        } catch (const NetworkError &error) {
            if (error.kind() != NetworkError::Kind::PreconditionFailed && error.kind() != NetworkError::Kind::NotFound)
                throw;
            const auto current = locate(api, op.fileId);
            if (!current)
                return; // gone already: done
            if (!destination.isEmpty() && current->path == destination)
                return; // moved already
            if (current->path == op.path)
                throw; // changed on the server (412) or not reachable by its path: refused
            action(current->path, current->etag);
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
        withCurrentPath([&](const QString &path, const QString &etag) { api.move(path, destination, etag); },
                        destination);
        Q_EMIT filesChanged();
        break;
    }
    case K::AlbumAdd: {
        const Album album = albumFor(albumId);
        const QString userPath = op.payload.value(u"userPath").toString(op.path);
        try {
            // 409 (already in the album, also after a lost answer) counts as done in addToAlbum.
            api.addToAlbum(album, userPath);
        } catch (const NetworkError &error) {
            if (error.kind() == NetworkError::Kind::PreconditionFailed)
                break; // COPY with `Overwrite: F` onto a child that is there: in the album already
            if (error.kind() != NetworkError::Kind::NotFound || op.fileId == 0)
                throw;
            // The file moved since it was queued: added from where it is now.
            const auto current = locate(api, op.fileId);
            if (!current || current->path == userPath)
                throw;
            api.addToAlbum(album, current->path);
        }
        Q_EMIT albumChanged(albumId);
        break;
    }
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
    case K::AlbumRename: {
        const QString newName = op.payload.value(u"newName").toString();
        try {
            api.renameAlbum(albumFor(albumId), newName);
        } catch (const NetworkError &error) {
            if (error.kind() != NetworkError::Kind::NotFound)
                throw;
            // The old name is gone: done when the album has the new name (the answer to an earlier attempt was lost).
            try {
                api.dav().propfind(api.albumUrl(albumFor(u"own:"_s + newName)), 0, {dav::prop::resourceType});
            } catch (const NetworkError &) {
                throw error;
            }
        }
        Q_EMIT albumsChanged();
        break;
    }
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
    case K::Metadata:
        executeMetadata(api, op);
        break;
    case K::UserConfig:
        api.setUserConfig(op.payload.value(u"key").toString(), op.payload.value(u"value").toString());
        break;
    }
}

void Outbox::executeMetadata(const net::PhotosApi &api, const PendingOperation &op)
{
    // Nextcloud 35+ (MetadataPropPatchPlugin, photos-server-api.md §11): stored as metadata, the file stays as it is.
    QList<std::pair<dav::QName, dav::PropValue>> set;
    QList<dav::QName> remove;
    if (op.payload.contains(u"capturedAt"))
        set.append({dav::prop::metadataOriginalDateTime, {dav::number(op.payload.value(u"capturedAt").toDouble())}});
    else if (op.payload.value(u"resetDate").toBool())
        set.append({dav::prop::metadataOriginalDateTime, {QString()}}); // back to the value read from the file
    if (op.payload.value(u"removeLocation").toBool()) {
        remove.append(dav::prop::metadataGps);
    } else if (op.payload.contains(u"latitude")) {
        const QString fragment = u"<nc:latitude>"_s + QString::number(op.payload.value(u"latitude").toDouble(), 'f', 7) +
                                 u"</nc:latitude><nc:longitude>"_s +
                                 QString::number(op.payload.value(u"longitude").toDouble(), 'f', 7) + u"</nc:longitude>"_s;
        set.append({dav::prop::metadataGps, {fragment, true}});
    }
    QString path = op.path;
    try {
        api.dav().proppatch(m_connection.filesUrl(path), set, remove);
    } catch (const NetworkError &error) {
        if (error.kind() != NetworkError::Kind::NotFound)
            throw;
        const auto current = api.currentPath(op.fileId);
        if (!current)
            throw;
        path = *current;
        api.dav().proppatch(m_connection.filesUrl(path), set, remove);
    }
    // Metadata changes touch neither ETag nor modification time, so a sync would not see them: read the item back
    // (with the place the server computed) on this thread's own connection.
    try {
        const auto items = api.items({op.fileId}, dav::prop::mediaIndex());
        if (!items.empty()) {
            static thread_local std::unique_ptr<AccountStore> writer;
            if (!writer || writer->path() != m_databasePath)
                writer = std::make_unique<AccountStore>(m_databasePath);
            writer->upsert(items);
        }
    } catch (const NetworkError &error) {
        qCInfo(lcOutbox) << "metadata written, reading back failed:" << error.description();
        Q_EMIT filesChanged();
    } catch (const SqlError &error) {
        qCWarning(lcOutbox) << "metadata written, storing failed:" << error.message();
    }
}

void Outbox::undo(const PendingOperation &op)
{
    // The next sync or collection refresh brings back the server's state of what the optimistic change touched.
    using K = PendingOperation::Kind;
    switch (op.kind) {
    case K::Metadata:
        // A reconciliation does not compare capture times: read the item back from the server.
        try {
            const auto items = net::PhotosApi(m_connection, m_cancel).items({op.fileId}, dav::prop::mediaIndex());
            store().upsert(items);
        } catch (const NetworkError &error) {
            qCInfo(lcOutbox) << "could not read back after a failed metadata change:" << error.description();
        }
        Q_EMIT filesChanged();
        break;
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
    case K::UserConfig:
        Q_EMIT userConfigRefused();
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
    bool userConfig = false;
    try {
        // A failed operation's optimistic change was undone when it failed (the photo is back, the album has its old
        // name): going back to pending applies it again, in the same transaction, as when it was queued.
        auto &db = store().db();
        db.transaction([&] {
            std::vector<PendingOperation> failed;
            {
                auto statement = db.prepare(
                    u"SELECT kind, payload, fileId, etag FROM operation WHERE state = 'failed' ORDER BY id"_s);
                while (statement.step()) {
                    const auto kind = PendingOperation::kindFromName(statement.text(0));
                    if (!kind)
                        continue; // `run` takes it out of the queue
                    PendingOperation op;
                    op.kind = *kind;
                    op.payload = QJsonDocument::fromJson(statement.text(1).toUtf8()).object();
                    op.fileId = statement.isNull(2) ? 0 : statement.int64(2);
                    op.etag = statement.text(3);
                    op.path = op.payload.value(u"path").toString();
                    failed.push_back(std::move(op));
                }
            }
            for (const auto &op : failed) {
                OutboxQueue::applyOptimistic(store(), op);
                userConfig = userConfig || op.kind == PendingOperation::Kind::UserConfig;
            }
            db.run(u"UPDATE operation SET state = 'pending', nextAttemptAt = NULL, lockedAttempts = 0, "
                   u"serverErrors = 0, serverErrorSince = NULL WHERE state = 'failed'"_s);
        });
    } catch (const SqlError &error) {
        reportDatabaseError(error);
        return;
    }
    // The session keeps its copy of the Photos user config: it reads it again with what is pending on top.
    if (userConfig)
        Q_EMIT userConfigRetried();
    m_backoffUntil = 0;
    m_cancel->reset();
    run();
}

void Outbox::discardFailed()
{
    try {
        store().db().run(u"DELETE FROM operation WHERE state = 'failed'"_s);
    } catch (const SqlError &error) {
        reportDatabaseError(error);
        return;
    }
    report();
    Q_EMIT filesChanged();
    Q_EMIT albumsChanged();
}

} // namespace ncp::store
