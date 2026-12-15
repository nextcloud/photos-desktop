// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The outbox (SPEC §5.4, §5.4.4): every user write is applied to the store at once and queued in `operation`; this
// worker sends them with retries and back-off, in order per file, and undoes the optimistic change when the server
// refuses for good. Lives on its own thread. Ported from photos-apple: PhotosStore/Sync/Outbox.swift.

#pragma once

#include "AccountStore.h"
#include "net/PhotosApi.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QThreadPool>
#include <QTimer>

namespace ncp::store {

struct PendingOperation
{
    enum class Kind {
        Favorite,
        Delete,
        Move,
        AlbumAdd,
        AlbumRemove,
        AlbumCreate,
        AlbumDelete,
        AlbumRename,
        AlbumUpdate,
        // Tags (discover): payload `tagId`, `tagName`, `userVisible`, `userAssignable`, `canAssign`.
        TagAssign,
        TagUnassign,
        // share-offline: the collaborators and public link of an own album (SPEC §7.6).
        AlbumCollaborators,
        // core-finish: capture time and place (payload capturedAt | resetDate, latitude + longitude | removeLocation)
        Metadata,
        // The Photos user config on the server (SPEC §4.7, Apple §7.25): payload `key`, `value` (the raw string the
        // config API takes). The session changes its copy of the config at once.
        UserConfig,
        Last_ = UserConfig
    };
    Kind kind = Kind::Favorite;
    FileId fileId = 0;
    QString path;
    QString etag;
    QJsonObject payload;

    static QString kindName(Kind kind);
    static std::optional<Kind> kindFromName(const QString &name);
};

/// share-offline: collaborators in an `AlbumCollaborators` payload (`base`, `desired`).
QList<Collaborator> collaboratorsFromJson(const QJsonArray &array);
QJsonArray collaboratorsToJson(const QList<Collaborator> &collaborators);

/// Queues operations from any thread (each call opens its own short-lived connection on the caller's store).
namespace OutboxQueue {
/// Applies the optimistic change and queues the operation in one transaction.
void enqueue(AccountStore &store, const PendingOperation &operation);
/// The optimistic change alone (inside the caller's transaction): what `enqueue` applies, and what Retry applies again
/// to an operation that failed and was undone. Applying it twice changes nothing more.
void applyOptimistic(AccountStore &store, const PendingOperation &operation);
int failedCount(AccountStore &store);
} // namespace OutboxQueue

class Outbox : public QObject
{
    Q_OBJECT
public:
    Outbox(QString databasePath, net::ServerConnection connection);
    ~Outbox() override;
    void cancel() { m_cancel->cancel(); }

public Q_SLOTS:
    /// Sends what is due. Safe to call often.
    void run();
    void retryFailed();
    void discardFailed();

Q_SIGNALS:
    void stateChanged(int pending, int failed, const QString &lastError);
    void unauthorized();
    /// An album changed on the server (refresh its content).
    void albumChanged(const QString &albumId);
    void albumsChanged();
    /// Files changed on the server (sync soon).
    void filesChanged();
    /// The server refused a change of the Photos user config: read the config again.
    void userConfigRefused();
    /// A refused change of the Photos user config is pending again (Retry): apply it to the session's copy again.
    void userConfigRetried();

private:
    struct Row
    {
        qint64 id;
        PendingOperation operation;
        int attempts;
        int lockedAttempts;
        /// Answers of HTTP 5xx so far, and when the first of them came.
        int serverErrors = 0;
        std::optional<double> serverErrorSince;
    };
    AccountStore &store();
    /// Sends one operation (on a thread of `m_pool`); throws `NetworkError`.
    void execute(const PendingOperation &operation);
    void executeMetadata(const net::PhotosApi &api, const PendingOperation &operation);
    /// Records the outcome of a sent operation (on the outbox thread).
    void completed(const Row &row, const std::optional<net::NetworkError> &error, const QString &otherError);
    void undo(const PendingOperation &operation);
    void finish(qint64 id);
    void report();
    void reportDatabaseError(const SqlError &error);
    void schedule(double seconds);

    QString m_databasePath;
    net::ServerConnection m_connection;
    std::unique_ptr<AccountStore> m_store;
    net::CancelTokenPtr m_cancel;
    QTimer *m_timer = nullptr;
    /// Up to 5 operations at the same time (SPEC §5.4.4), each on a thread of its own.
    QThreadPool m_pool;
    QSet<qint64> m_inFlight;
    double m_backoffUntil = 0;
    int m_backoffStep = 0;
    /// What was reported last (repeated with the error when the database cannot be read).
    int m_reportedPending = 0;
    int m_reportedFailed = 0;
};

} // namespace ncp::store
