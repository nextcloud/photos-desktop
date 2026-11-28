// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "RecipeSync.h"

#include "store/AccountStore.h"
#include "store/Sqlite.h"

#include <QJsonDocument>
#include <QLoggingCategory>

Q_LOGGING_CATEGORY(lcEditSync, "ncp.edit.sync")

using namespace Qt::StringLiterals;

namespace ncp::edit {

// MARK: - RecipeStore

RecipeStore::RecipeStore(store::Database &db)
    : m_db(db)
{
}

static StoredRecipe rowFrom(store::Statement &statement)
{
    StoredRecipe row;
    row.fileId = statement.int64(0);
    row.json = statement.isNull(1) ? QByteArray() : statement.text(1).toUtf8();
    row.etag = statement.isNull(2) ? QString() : statement.text(2);
    row.updatedAt = statement.real(3);
    row.newerFormat = statement.boolean(4);
    row.pending = statement.integer(5);
    return row;
}

std::vector<StoredRecipe> RecipeStore::all()
{
    std::vector<StoredRecipe> rows;
    auto statement = m_db.prepare(u"SELECT fileId, json, etag, updatedAt, newerFormat, pending FROM editRecipe"_s);
    while (statement.step())
        rows.push_back(rowFrom(statement));
    return rows;
}

std::optional<StoredRecipe> RecipeStore::get(FileId fileId)
{
    auto statement = m_db.prepare(u"SELECT fileId, json, etag, updatedAt, newerFormat, pending FROM editRecipe WHERE fileId = ?"_s);
    statement.bind(1, qint64(fileId));
    if (!statement.step())
        return std::nullopt;
    return rowFrom(statement);
}

std::vector<StoredRecipe> RecipeStore::pending()
{
    std::vector<StoredRecipe> rows;
    auto statement =
        m_db.prepare(u"SELECT fileId, json, etag, updatedAt, newerFormat, pending FROM editRecipe WHERE pending != 0 ORDER BY updatedAt"_s);
    while (statement.step())
        rows.push_back(rowFrom(statement));
    return rows;
}

void RecipeStore::putLocal(FileId fileId, const QByteArray &json, double updatedAt)
{
    m_db.run(u"INSERT INTO editRecipe(fileId, json, updatedAt, newerFormat, pending) VALUES (?, ?, ?, 0, 1) "
             u"ON CONFLICT(fileId) DO UPDATE SET json = excluded.json, updatedAt = excluded.updatedAt, newerFormat = 0, pending = 1"_s,
             {qint64(fileId), QString::fromUtf8(json), updatedAt});
}

void RecipeStore::revertLocal(FileId fileId, double updatedAt)
{
    m_db.transaction([&] {
        const auto row = get(fileId);
        if (!row)
            return;
        if (row->etag.isEmpty())
            remove(fileId);
        else
            m_db.run(u"UPDATE editRecipe SET json = NULL, updatedAt = ?, newerFormat = 0, pending = 2 WHERE fileId = ?"_s,
                     {updatedAt, qint64(fileId)});
    });
}

void RecipeStore::storeServer(FileId fileId, const QByteArray &json, const QString &etag, double updatedAt, bool newerFormat)
{
    m_db.run(u"INSERT INTO editRecipe(fileId, json, etag, updatedAt, newerFormat, pending) VALUES (?, ?, ?, ?, ?, 0) "
             u"ON CONFLICT(fileId) DO UPDATE SET json = excluded.json, etag = excluded.etag, updatedAt = excluded.updatedAt, "
             u"newerFormat = excluded.newerFormat, pending = 0"_s,
             {qint64(fileId), QString::fromUtf8(json), store::sqlNullable(etag), updatedAt, qint64(newerFormat ? 1 : 0)});
}

void RecipeStore::remove(FileId fileId)
{
    m_db.run(u"DELETE FROM editRecipe WHERE fileId = ?"_s, {qint64(fileId)});
}

ConflictWinner resolveConflict(double localUpdatedAt, double serverUpdatedAt)
{
    return localUpdatedAt > serverUpdatedAt ? ConflictWinner::Local : ConflictWinner::Server;
}

// MARK: - RecipeSync

namespace {
QString unquoted(QString etag)
{
    if (etag.startsWith(u"W/"_s))
        etag = etag.mid(2);
    if (etag.size() >= 2 && etag.startsWith(u'"') && etag.endsWith(u'"'))
        etag = etag.mid(1, etag.size() - 2);
    return etag;
}

QString etagOf(const net::Response &response)
{
    QString etag = QString::fromUtf8(response.header("oc-etag"));
    if (etag.isEmpty())
        etag = QString::fromUtf8(response.header("etag"));
    return unquoted(etag);
}

double updatedAtOf(const QByteArray &json)
{
    const auto parsed = EditRecipe::parse(json);
    if (parsed.recipe)
        return parsed.recipe->updatedAt.toMSecsSinceEpoch() / 1000.0;
    // A newer format still has an `updatedAt` we can compare.
    const auto object = QJsonDocument::fromJson(json).object();
    return EditRecipe::parseDate(object.value(u"updatedAt"_s).toString()).toMSecsSinceEpoch() / 1000.0;
}
} // namespace

RecipeSync::RecipeSync(QString databasePath, net::ServerConnection connection)
    : m_databasePath(std::move(databasePath))
    , m_connection(std::move(connection))
{
}

RecipeSync::~RecipeSync() = default;

store::AccountStore &RecipeSync::db()
{
    if (!m_store)
        m_store = std::make_unique<store::AccountStore>(m_databasePath);
    return *m_store;
}

std::tuple<int, QByteArray, QString> RecipeSync::fetch(FileId fileId)
{
    net::DavClient dav(m_connection);
    net::Request request;
    request.method = "GET";
    request.url = m_connection.filesUrl(recipePath(fileId));
    request.headers = m_connection.standardHeaders();
    request.retry = true;
    const auto response = dav.send(request);
    return {response.status, response.data, etagOf(response)};
}

void RecipeSync::takeServer(FileId fileId, const QByteArray &json, const QString &etag, QList<FileId> &touched)
{
    const auto parsed = EditRecipe::parse(json);
    if (parsed.error == EditRecipe::ParseError::NotARecipe) {
        qCWarning(lcEditSync) << "not a recipe on the server:" << fileId;
        RecipeStore(db().db()).remove(fileId);
    } else {
        RecipeStore(db().db()).storeServer(fileId, json, etag, updatedAtOf(json), parsed.error == EditRecipe::ParseError::NewerFormat);
    }
    touched.append(fileId);
}

bool RecipeSync::upload(const StoredRecipe &row, QList<FileId> &touched, int attempt)
{
    net::DavClient dav(m_connection);
    net::Request request;
    request.method = "PUT";
    request.url = m_connection.filesUrl(recipePath(row.fileId));
    request.headers = m_connection.standardHeaders();
    request.header("Content-Type", "application/json; charset=utf-8");
    if (row.etag.isEmpty())
        request.header("If-None-Match", "*");
    else
        request.header("If-Match", '"' + row.etag.toUtf8() + '"');
    request.body = row.json;
    const auto response = dav.send(request);
    if (response.isSuccess()) {
        QString etag = etagOf(response);
        if (etag.isEmpty()) // Some servers answer without an ETag: read it back.
            etag = std::get<2>(fetch(row.fileId));
        // Only when nothing newer was saved meanwhile.
        if (const auto now = RecipeStore(db().db()).get(row.fileId); now && now->updatedAt == row.updatedAt && now->pending == StoredRecipe::Upload)
            RecipeStore(db().db()).storeServer(row.fileId, row.json, etag, row.updatedAt, false);
        else if (now)
            db().db().run(u"UPDATE editRecipe SET etag = ? WHERE fileId = ?"_s, {etag, qint64(row.fileId)});
        return true;
    }
    if ((response.status == 404 || response.status == 409) && attempt == 0) {
        dav.mkcolRecursive(folderPath());
        return upload(row, touched, attempt + 1);
    }
    if (response.status == 412 && attempt < 3) {
        // Somebody else wrote it (or it exists already): the later edit wins (EDIT-FORMAT §2).
        const auto [status, json, etag] = fetch(row.fileId);
        if (status == 404) {
            StoredRecipe again = row;
            again.etag.clear();
            return upload(again, touched, attempt + 1);
        }
        if (status < 200 || status >= 300)
            net::HttpClient::throwIfError(net::Response{status, {}, json, {}});
        const auto parsed = EditRecipe::parse(json);
        if (parsed.error != EditRecipe::ParseError::NewerFormat && resolveConflict(row.updatedAt, updatedAtOf(json)) == ConflictWinner::Local) {
            StoredRecipe again = row;
            again.etag = etag;
            return upload(again, touched, attempt + 1);
        }
        takeServer(row.fileId, json, etag, touched);
        return true;
    }
    net::HttpClient::throwIfError(response);
    return false;
}

bool RecipeSync::removeOnServer(const StoredRecipe &row, QList<FileId> &touched)
{
    net::DavClient dav(m_connection);
    net::Request request;
    request.method = "DELETE";
    request.url = m_connection.filesUrl(recipePath(row.fileId));
    request.headers = m_connection.standardHeaders();
    if (!row.etag.isEmpty())
        request.header("If-Match", '"' + row.etag.toUtf8() + '"');
    const auto response = dav.send(request);
    if (response.isSuccess() || response.status == 404) {
        if (const auto now = RecipeStore(db().db()).get(row.fileId); now && now->pending == StoredRecipe::Delete)
            RecipeStore(db().db()).remove(row.fileId);
        return true;
    }
    if (response.status == 412) {
        const auto [status, json, etag] = fetch(row.fileId);
        if (status == 404) {
            RecipeStore(db().db()).remove(row.fileId);
            return true;
        }
        const auto parsed = EditRecipe::parse(json);
        if (parsed.error != EditRecipe::ParseError::NewerFormat && resolveConflict(row.updatedAt, updatedAtOf(json)) == ConflictWinner::Local) {
            StoredRecipe again = row;
            again.etag = etag;
            return removeOnServer(again, touched);
        }
        takeServer(row.fileId, json, etag, touched);
        return true;
    }
    net::HttpClient::throwIfError(response);
    return false;
}

void RecipeSync::push()
{
    QList<FileId> touched;
    try {
        for (const auto &row : RecipeStore(db().db()).pending()) {
            if (row.pending == StoredRecipe::Upload)
                upload(row, touched);
            else if (row.pending == StoredRecipe::Delete)
                removeOnServer(row, touched);
        }
    } catch (const net::NetworkError &error) {
        // Offline changes wait for the next sync (EDIT-FORMAT §2).
        qCInfo(lcEditSync) << "push stopped:" << error.description();
        if (!error.isTransient() && error.kind() != net::NetworkError::Kind::Offline)
            Q_EMIT failed(error.description());
    } catch (const store::SqlError &error) {
        qCWarning(lcEditSync) << error.message();
    }
    if (!touched.isEmpty())
        Q_EMIT changed(touched);
}

void RecipeSync::pull(bool force)
{
    QList<FileId> touched;
    try {
        net::DavClient dav(m_connection);
        auto &store = db();
        RecipeStore recipes(store.db());
        const QString folderKey = QString::fromUtf16(RecipeStore::folderEtagKey);
        std::vector<dav::Resource> listing;
        try {
            listing = dav.propfind(m_connection.filesUrl(folderPath()), 0, {dav::prop::etag});
        } catch (const net::NetworkError &error) {
            if (error.kind() != net::NetworkError::Kind::NotFound)
                throw;
            // No folder: no recipes on the server; those we had were reverted elsewhere.
            for (const auto &row : recipes.all()) {
                if (row.pending == StoredRecipe::Synced && !row.etag.isEmpty()) {
                    recipes.remove(row.fileId);
                    touched.append(row.fileId);
                }
            }
            store.setSyncValue(folderKey, std::nullopt);
            if (!touched.isEmpty())
                Q_EMIT changed(touched);
            return;
        }
        const QString folderEtag = listing.empty() ? QString() : unquoted(listing.front().string(dav::prop::etag).value_or(QString()));
        if (!force && !folderEtag.isEmpty() && store.syncValue(folderKey) == folderEtag)
            return;
        const auto children = dav.propfind(m_connection.filesUrl(folderPath()), 1, {dav::prop::etag, dav::prop::fileId});
        QHash<FileId, QString> server;
        for (const auto &resource : children) {
            if (resource.isCollection())
                continue;
            const QString name = resource.lastPathComponent();
            if (!name.endsWith(u".json"_s))
                continue;
            bool ok = false;
            const FileId fileId = name.chopped(5).toLongLong(&ok);
            if (ok && fileId > 0)
                server.insert(fileId, unquoted(resource.string(dav::prop::etag).value_or(QString())));
        }
        QHash<FileId, StoredRecipe> local;
        for (const auto &row : recipes.all())
            local.insert(row.fileId, row);
        for (auto it = server.cbegin(); it != server.cend(); ++it) {
            const auto found = local.constFind(it.key());
            // Local changes go out first; a conflict is decided when they do.
            if (found != local.cend() && (found->pending != StoredRecipe::Synced || found->etag == it.value()))
                continue;
            const auto [status, json, etag] = fetch(it.key());
            if (status >= 200 && status < 300)
                takeServer(it.key(), json, etag.isEmpty() ? it.value() : etag, touched);
        }
        // Gone from the server: reverted on another device.
        for (const auto &row : std::as_const(local)) {
            if (row.pending == StoredRecipe::Synced && !row.etag.isEmpty() && !server.contains(row.fileId)) {
                recipes.remove(row.fileId);
                touched.append(row.fileId);
            }
        }
        store.setSyncValue(folderKey, folderEtag.isEmpty() ? std::nullopt : std::optional<QString>(folderEtag));
    } catch (const net::NetworkError &error) {
        qCInfo(lcEditSync) << "pull stopped:" << error.description();
    } catch (const store::SqlError &error) {
        qCWarning(lcEditSync) << error.message();
    }
    if (!touched.isEmpty())
        Q_EMIT changed(touched);
}

} // namespace ncp::edit
