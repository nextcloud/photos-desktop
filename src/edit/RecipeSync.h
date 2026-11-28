// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Edit recipes on the server and in the account database (EDIT-FORMAT §1–2): one JSON file per photo in
// `/.nextcloud-photos/edits/<fileId>.json`, written with `If-Match` / `If-None-Match: *`, folders made on 404/409,
// conflicts decided by `updatedAt`, reverts as `DELETE` with `If-Match`; pulled with a PROPFIND of the folder (depth 0,
// and depth 1 only when its ETag changed). `RecipeStore` is the local copy (table `editRecipe`), `RecipeSync` the
// worker that talks to the server on its own thread.
// Ported in spirit from photos-apple: PhotosMedia/Editing/EditLibrary.swift.

#pragma once

#include "EditRecipe.h"
#include "model/Model.h"
#include "net/Client.h"

#include <QObject>

#include <memory>

namespace ncp::store {
class AccountStore;
class Database;
} // namespace ncp::store

namespace ncp::edit {

/// One row of `editRecipe`.
struct StoredRecipe
{
    enum Pending { Synced = 0, Upload = 1, Delete = 2 };
    FileId fileId = 0;
    /// The recipe's JSON; empty for a revert that has not reached the server.
    QByteArray json;
    /// ETag of the server's version this one is based on; empty when the server has none.
    QString etag;
    /// When the user made the change (Unix seconds): decides conflicts.
    double updatedAt = 0;
    /// Written by a newer app: shown as the original, never overwritten without asking.
    bool newerFormat = false;
    int pending = Synced;
};

class RecipeStore
{
public:
    explicit RecipeStore(store::Database &db);

    std::vector<StoredRecipe> all();
    std::optional<StoredRecipe> get(FileId fileId);
    std::vector<StoredRecipe> pending();
    /// A local edit: uploaded with the next push.
    void putLocal(FileId fileId, const QByteArray &json, double updatedAt);
    /// Back to the original: deleted on the server with the next push (or forgotten when the server has none).
    void revertLocal(FileId fileId, double updatedAt);
    /// The server's version (after a pull, a successful write or a lost conflict).
    void storeServer(FileId fileId, const QByteArray &json, const QString &etag, double updatedAt, bool newerFormat);
    void remove(FileId fileId);
    static constexpr const char16_t *folderEtagKey = u"edits.folderEtag";

private:
    store::Database &m_db;
};

/// Decides a conflict (EDIT-FORMAT §2): the edit with the later `updatedAt` wins; equal times keep the server's.
enum class ConflictWinner { Local, Server };
ConflictWinner resolveConflict(double localUpdatedAt, double serverUpdatedAt);

class RecipeSync : public QObject
{
    Q_OBJECT
public:
    RecipeSync(QString databasePath, net::ServerConnection connection);
    ~RecipeSync() override;

    static QString folderPath() { return QStringLiteral("/.nextcloud-photos/edits"); }
    static QString recipePath(FileId fileId) { return folderPath() + u'/' + QString::number(fileId) + u".json"; }

public Q_SLOTS:
    /// Sends the local changes.
    void push();
    /// Reads what changed on the server (`force`: list the folder even when its ETag did not change).
    void pull(bool force = false);

Q_SIGNALS:
    /// Recipes of these files changed in the database (from the server, or a conflict the server won).
    void changed(const QList<ncp::FileId> &fileIds);
    void failed(const QString &message);

private:
    store::AccountStore &db();
    bool upload(const StoredRecipe &row, QList<FileId> &changed, int attempt = 0);
    bool removeOnServer(const StoredRecipe &row, QList<FileId> &changed);
    /// The server's recipe: (status, json, etag).
    std::tuple<int, QByteArray, QString> fetch(FileId fileId);
    void takeServer(FileId fileId, const QByteArray &json, const QString &etag, QList<FileId> &changed);

    QString m_databasePath;
    net::ServerConnection m_connection;
    std::unique_ptr<store::AccountStore> m_store;
};

} // namespace ncp::edit
