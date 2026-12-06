// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// A thin C++ wrapper around SQLite (SPEC §3.2, §4.2): connections, prepared statements, transactions, and change
// notifications per table (the role GRDB's ValueObservation plays in the Apple app). One connection per thread;
// WAL mode lets readers and one writer work at the same time.

#pragma once

#include <QByteArray>
#include <QObject>
#include <QSet>
#include <QString>
#include <QVariant>

#include <exception>
#include <functional>
#include <memory>
#include <optional>
#include <variant>

struct sqlite3;
struct sqlite3_stmt;

namespace ncp::store {

class SqlError : public std::exception
{
public:
    SqlError(int code, QString message);
    int code() const { return m_code; }
    QString message() const { return m_message; }
    const char *what() const noexcept override { return m_what.constData(); }

private:
    int m_code;
    QString m_message;
    QByteArray m_what;
};

/// A value bound to a statement parameter.
using SqlValue = std::variant<std::nullptr_t, qint64, double, QString, QByteArray>;

template<typename T>
SqlValue sqlValue(const std::optional<T> &value)
{
    if (!value)
        return nullptr;
    if constexpr (std::is_integral_v<T>)
        return qint64(*value);
    else if constexpr (std::is_floating_point_v<T>)
        return double(*value);
    else
        return *value;
}
inline SqlValue sqlValue(bool value) { return qint64(value ? 1 : 0); }
inline SqlValue sqlValue(int value) { return qint64(value); }
inline SqlValue sqlValue(qint64 value) { return value; }
inline SqlValue sqlValue(double value) { return value; }
inline SqlValue sqlValue(const QString &value) { return value; }
inline SqlValue sqlValue(const char16_t *value) { return QString::fromUtf16(value); }
/// Empty strings are stored as NULL.
inline SqlValue sqlNullable(const QString &value) { return value.isEmpty() ? SqlValue(nullptr) : SqlValue(value); }

class Statement
{
public:
    Statement(sqlite3 *db, const QString &sql);
    ~Statement();
    Statement(const Statement &) = delete;
    Statement &operator=(const Statement &) = delete;
    Statement(Statement &&other) noexcept;

    Statement &bind(int index, const SqlValue &value); // 1-based
    Statement &bindAll(const QList<SqlValue> &values);
    /// Steps once; true while there is a row.
    bool step();
    void reset();
    /// Runs to completion (for writes).
    void run();

    int columnCount() const;
    bool isNull(int column) const;
    qint64 int64(int column) const;
    int integer(int column) const { return int(int64(column)); }
    bool boolean(int column) const { return int64(column) != 0; }
    double real(int column) const;
    QString text(int column) const;
    QByteArray blob(int column) const;
    QVariant variant(int column) const;
    std::optional<qint64> optInt64(int column) const;
    std::optional<int> optInt(int column) const;
    std::optional<double> optReal(int column) const;

private:
    sqlite3 *m_db;
    sqlite3_stmt *m_stmt = nullptr;
};

/// Emits which tables of which database file changed, after each commit (from the writing thread).
class ChangeHub : public QObject
{
    Q_OBJECT
public:
    static ChangeHub &instance();

Q_SIGNALS:
    void tablesChanged(const QString &databasePath, const QSet<QString> &tables);
};

class Database
{
public:
    enum class Mode { ReadWrite, ReadOnly };
    explicit Database(const QString &path, Mode mode = Mode::ReadWrite);
    ~Database();
    Database(const Database &) = delete;
    Database &operator=(const Database &) = delete;

    QString path() const { return m_path; }
    sqlite3 *handle() const { return m_db; }

    void exec(const QString &sql);
    Statement prepare(const QString &sql) const;
    /// Runs a statement with arguments and returns the number of changed rows.
    int run(const QString &sql, const QList<SqlValue> &args = {});
    /// First column of the first row, if any.
    std::optional<QVariant> scalar(const QString &sql, const QList<SqlValue> &args = {});
    qint64 lastInsertRowId() const;
    int changes() const;

    /// Runs `body` in an IMMEDIATE transaction; rolls back when it throws.
    void transaction(const std::function<void()> &body);
    bool inTransaction() const { return m_transactionDepth > 0; }
    /// Counts `table` as changed by the running transaction, for a write SQLite does not report row by row (a
    /// `DELETE` without `WHERE` of a table without triggers). Observers hear of it after the commit, as usual.
    void markChanged(const QString &table) { m_pendingTables.insert(table); }

    int userVersion();
    void setUserVersion(int version);

private:
    static void updateHook(void *self, int op, const char *dbName, const char *table, long long rowid);
    static int commitHook(void *self);
    static void rollbackHook(void *self);
    static int walHook(void *self, sqlite3 *db, const char *dbName, int pages);
    void flushChanges();

    QString m_path;
    sqlite3 *m_db = nullptr;
    int m_transactionDepth = 0;
    QSet<QString> m_pendingTables;
    bool m_committing = false;
};

/// "?,?,?" for `count` placeholders.
QString placeholders(qsizetype count);
/// "1,2,3" for an id list (ids are integers, safe to inline).
QString idList(const QList<qint64> &ids);

} // namespace ncp::store
