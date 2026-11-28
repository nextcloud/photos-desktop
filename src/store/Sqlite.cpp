// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Sqlite.h"

#include <QDir>
#include <QFileInfo>
#include <QLoggingCategory>

#include <sqlite3.h>

Q_LOGGING_CATEGORY(lcSql, "ncp.store")

namespace ncp::store {

SqlError::SqlError(int code, QString message)
    : m_code(code)
    , m_message(std::move(message))
    , m_what(m_message.toUtf8())
{
}

static QString errorMessage(sqlite3 *db)
{
    return QString::fromUtf8(sqlite3_errmsg(db));
}

Statement::Statement(sqlite3 *db, const QString &sql)
    : m_db(db)
{
    const QByteArray utf8 = sql.toUtf8();
    const int rc = sqlite3_prepare_v2(db, utf8.constData(), int(utf8.size()), &m_stmt, nullptr);
    if (rc != SQLITE_OK)
        throw SqlError(rc, errorMessage(db) + u" in: " + sql.left(200));
}

Statement::~Statement()
{
    if (m_stmt)
        sqlite3_finalize(m_stmt);
}

Statement::Statement(Statement &&other) noexcept
    : m_db(other.m_db)
    , m_stmt(other.m_stmt)
{
    other.m_stmt = nullptr;
}

Statement &Statement::bind(int index, const SqlValue &value)
{
    int rc = SQLITE_OK;
    if (std::holds_alternative<std::nullptr_t>(value)) {
        rc = sqlite3_bind_null(m_stmt, index);
    } else if (const auto *i = std::get_if<qint64>(&value)) {
        rc = sqlite3_bind_int64(m_stmt, index, *i);
    } else if (const auto *d = std::get_if<double>(&value)) {
        rc = sqlite3_bind_double(m_stmt, index, *d);
    } else if (const auto *s = std::get_if<QString>(&value)) {
        const QByteArray utf8 = s->toUtf8();
        rc = sqlite3_bind_text(m_stmt, index, utf8.constData(), int(utf8.size()), SQLITE_TRANSIENT);
    } else if (const auto *b = std::get_if<QByteArray>(&value)) {
        rc = sqlite3_bind_blob(m_stmt, index, b->constData(), int(b->size()), SQLITE_TRANSIENT);
    }
    if (rc != SQLITE_OK)
        throw SqlError(rc, errorMessage(m_db));
    return *this;
}

Statement &Statement::bindAll(const QList<SqlValue> &values)
{
    for (int i = 0; i < values.size(); ++i)
        bind(i + 1, values[i]);
    return *this;
}

bool Statement::step()
{
    const int rc = sqlite3_step(m_stmt);
    if (rc == SQLITE_ROW)
        return true;
    if (rc == SQLITE_DONE)
        return false;
    throw SqlError(rc, errorMessage(m_db));
}

void Statement::reset()
{
    sqlite3_reset(m_stmt);
    sqlite3_clear_bindings(m_stmt);
}

void Statement::run()
{
    while (step()) {
    }
}

int Statement::columnCount() const
{
    return sqlite3_column_count(m_stmt);
}

bool Statement::isNull(int column) const
{
    return sqlite3_column_type(m_stmt, column) == SQLITE_NULL;
}

qint64 Statement::int64(int column) const
{
    return sqlite3_column_int64(m_stmt, column);
}

double Statement::real(int column) const
{
    return sqlite3_column_double(m_stmt, column);
}

QString Statement::text(int column) const
{
    const auto *data = reinterpret_cast<const char *>(sqlite3_column_text(m_stmt, column));
    if (!data)
        return {};
    return QString::fromUtf8(data, sqlite3_column_bytes(m_stmt, column));
}

QByteArray Statement::blob(int column) const
{
    const auto *data = static_cast<const char *>(sqlite3_column_blob(m_stmt, column));
    return data ? QByteArray(data, sqlite3_column_bytes(m_stmt, column)) : QByteArray();
}

QVariant Statement::variant(int column) const
{
    switch (sqlite3_column_type(m_stmt, column)) {
    case SQLITE_INTEGER:
        return QVariant(int64(column));
    case SQLITE_FLOAT:
        return QVariant(real(column));
    case SQLITE_BLOB:
        return QVariant(blob(column));
    case SQLITE_NULL:
        return {};
    default:
        return QVariant(text(column));
    }
}

std::optional<qint64> Statement::optInt64(int column) const
{
    return isNull(column) ? std::nullopt : std::optional(int64(column));
}

std::optional<int> Statement::optInt(int column) const
{
    return isNull(column) ? std::nullopt : std::optional(integer(column));
}

std::optional<double> Statement::optReal(int column) const
{
    return isNull(column) ? std::nullopt : std::optional(real(column));
}

ChangeHub &ChangeHub::instance()
{
    static ChangeHub hub;
    return hub;
}

Database::Database(const QString &path, Mode mode)
    : m_path(path)
{
    if (path != u":memory:")
        QDir().mkpath(QFileInfo(path).absolutePath());
    const int flags = (mode == Mode::ReadOnly ? SQLITE_OPEN_READONLY : SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE) |
                      SQLITE_OPEN_NOMUTEX;
    const int rc = sqlite3_open_v2(path.toUtf8().constData(), &m_db, flags, nullptr);
    if (rc != SQLITE_OK) {
        const QString message = m_db ? errorMessage(m_db) : QStringLiteral("cannot open database");
        if (m_db)
            sqlite3_close(m_db);
        m_db = nullptr;
        throw SqlError(rc, message);
    }
    sqlite3_busy_timeout(m_db, 5000);
    sqlite3_extended_result_codes(m_db, 1);
    if (mode == Mode::ReadWrite) {
        exec(QStringLiteral("PRAGMA journal_mode = WAL"));
        exec(QStringLiteral("PRAGMA synchronous = NORMAL"));
        exec(QStringLiteral("PRAGMA foreign_keys = ON"));
        sqlite3_update_hook(m_db, &Database::updateHook, this);
        sqlite3_commit_hook(m_db, &Database::commitHook, this);
        sqlite3_rollback_hook(m_db, &Database::rollbackHook, this);
        sqlite3_wal_hook(m_db, &Database::walHook, this);
    }
}

Database::~Database()
{
    if (m_db)
        sqlite3_close_v2(m_db);
}

void Database::updateHook(void *self, int, const char *, const char *table, long long)
{
    static_cast<Database *>(self)->m_pendingTables.insert(QString::fromUtf8(table));
}

int Database::commitHook(void *self)
{
    static_cast<Database *>(self)->m_committing = true;
    return 0;
}

void Database::rollbackHook(void *self)
{
    auto *db = static_cast<Database *>(self);
    db->m_pendingTables.clear();
    db->m_committing = false;
}

int Database::walHook(void *self, sqlite3 *db, const char *dbName, int pages)
{
    auto *database = static_cast<Database *>(self);
    database->flushChanges();
    // Keep SQLite's default auto-checkpoint behaviour.
    if (pages >= 1000)
        sqlite3_wal_checkpoint_v2(db, dbName, SQLITE_CHECKPOINT_PASSIVE, nullptr, nullptr);
    return SQLITE_OK;
}

void Database::flushChanges()
{
    m_committing = false;
    if (m_pendingTables.isEmpty())
        return;
    QSet<QString> tables;
    tables.swap(m_pendingTables);
    // FTS shadow tables are noise for observers.
    for (auto it = tables.begin(); it != tables.end();) {
        if (it->startsWith(u"searchIndex_"))
            it = tables.erase(it);
        else
            ++it;
    }
    if (!tables.isEmpty())
        Q_EMIT ChangeHub::instance().tablesChanged(m_path, tables);
}

void Database::exec(const QString &sql)
{
    char *error = nullptr;
    const int rc = sqlite3_exec(m_db, sql.toUtf8().constData(), nullptr, nullptr, &error);
    if (rc != SQLITE_OK) {
        const QString message = error ? QString::fromUtf8(error) : errorMessage(m_db);
        sqlite3_free(error);
        throw SqlError(rc, message + u" in: " + sql.left(200));
    }
}

Statement Database::prepare(const QString &sql) const
{
    return Statement(m_db, sql);
}

int Database::run(const QString &sql, const QList<SqlValue> &args)
{
    auto statement = prepare(sql);
    statement.bindAll(args);
    statement.run();
    return sqlite3_changes(m_db);
}

std::optional<QVariant> Database::scalar(const QString &sql, const QList<SqlValue> &args)
{
    auto statement = prepare(sql);
    statement.bindAll(args);
    if (!statement.step() || statement.isNull(0))
        return std::nullopt;
    return statement.variant(0);
}

qint64 Database::lastInsertRowId() const
{
    return sqlite3_last_insert_rowid(m_db);
}

int Database::changes() const
{
    return sqlite3_changes(m_db);
}

void Database::transaction(const std::function<void()> &body)
{
    if (m_transactionDepth > 0) {
        ++m_transactionDepth;
        try {
            body();
        } catch (...) {
            --m_transactionDepth;
            throw;
        }
        --m_transactionDepth;
        return;
    }
    exec(QStringLiteral("BEGIN IMMEDIATE"));
    m_transactionDepth = 1;
    try {
        body();
        m_transactionDepth = 0;
        exec(QStringLiteral("COMMIT"));
    } catch (...) {
        m_transactionDepth = 0;
        try {
            exec(QStringLiteral("ROLLBACK"));
        } catch (...) {
        }
        throw;
    }
}

int Database::userVersion()
{
    auto statement = prepare(QStringLiteral("PRAGMA user_version"));
    return statement.step() ? statement.integer(0) : 0;
}

void Database::setUserVersion(int version)
{
    exec(QStringLiteral("PRAGMA user_version = %1").arg(version));
}

QString placeholders(qsizetype count)
{
    QString result;
    result.reserve(count * 2);
    for (qsizetype i = 0; i < count; ++i)
        result += i ? QStringLiteral(",?") : QStringLiteral("?");
    return result;
}

QString idList(const QList<qint64> &ids)
{
    QStringList parts;
    parts.reserve(ids.size());
    for (const auto id : ids)
        parts.append(QString::number(id));
    return parts.join(u',');
}

} // namespace ncp::store
