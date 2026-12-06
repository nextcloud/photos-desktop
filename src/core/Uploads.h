// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Manual uploads (SPEC §7.16, Apple §7.17): the transfers list the UI shows (progress per file, cancel, retry, a
// summary while uploads run) and the worker thread that sends one file at a time with `net::Uploader`. Destination:
// the Photos upload folder (`photosLocation`), or that folder and then an album. After an upload the new file goes into
// the local index (its properties fetched by file id), so it shows up before the next sync.
// The queue is kept in the account's database (`store::UploadQueueStore`): what was not sent when the app quit or
// crashed is read again when the account's session opens and goes on; failed uploads stay in the list for Retry.
// Dropped folders are walked on a worker thread ("preparing"), never on the GUI thread.
// Ported in spirit from photos-apple: PhotosCore/Uploads/UploadQueue.swift and TransfersIndicatorState.swift.

#pragma once

#include "LocalFiles.h"
#include "net/Http.h"

#include <QAbstractListModel>
#include <QPointer>
#include <QThread>

#include <functional>
#include <memory>

namespace ncp::store {
class AccountStore;
class UploadQueueStore;
} // namespace ncp::store

namespace ncp::core {

class AppModel;
class Session;

/// What the worker needs for one upload; copied to its thread.
struct UploadTask
{
    int id = 0;
    QString localPath;
    QString folder;
    QString name;
    net::ServerConnection connection;
    QString databasePath;
    QStringList sourceFolders;
    QList<dav::QName> indexProperties;
    net::CancelTokenPtr cancel;
};

/// Sends uploads on its own thread, one at a time.
class UploadWorker : public QObject
{
    Q_OBJECT
public:
    UploadWorker();
    ~UploadWorker() override;
    void run(const UploadTask &task);
    /// Closes the cached connections to account databases, except the one at `keepPath` (on the worker's thread).
    void dropStores(const QString &keepPath = {});

Q_SIGNALS:
    void progress(int id, qint64 sent, qint64 total);
    /// `error` is empty on success; `cancelled` after the user's cancel.
    void finished(int id, qint64 fileId, const QString &remotePath, bool indexed, const QString &error, bool cancelled);

private:
    store::AccountStore &storeFor(const QString &path);
    std::map<QString, std::unique_ptr<store::AccountStore>> m_stores;
};

class Uploads : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY summaryChanged)
    Q_PROPERTY(bool running READ running NOTIFY summaryChanged)
    /// Dropped folders are being read; their files are not in the list yet.
    Q_PROPERTY(bool preparing READ preparing NOTIFY summaryChanged)
    Q_PROPERTY(int activeCount READ activeCount NOTIFY summaryChanged)
    Q_PROPERTY(int failedCount READ failedCount NOTIFY summaryChanged)
    Q_PROPERTY(int batchTotal READ batchTotal NOTIFY summaryChanged)
    Q_PROPERTY(int batchDone READ batchDone NOTIFY summaryChanged)
    Q_PROPERTY(double fraction READ fraction NOTIFY summaryChanged)
    Q_PROPERTY(QString summary READ summary NOTIFY summaryChanged)
    /// What a quit would interrupt now, as the text of the question (uploads, a backup, an import; `QuitGuard`); empty
    /// when nothing runs.
    Q_PROPERTY(QString quitQuestion READ quitQuestion NOTIFY quitQuestionChanged)

public:
    enum State { Waiting, Uploading, Done, Failed, Cancelled };
    Q_ENUM(State)
    enum Roles {
        IdRole = Qt::UserRole + 1,
        NameRole,
        LocalPathRole,
        FolderRole,
        StateRole,
        ProgressRole,
        SizeRole,
        ErrorRole,
        AlbumTitleRole,
        RemotePathRole,
        FileIdRole,
        IsVideoRole
    };

    explicit Uploads(AppModel *app, QObject *parent = nullptr);
    ~Uploads() override;

    int count() const { return int(m_jobs.size()); }
    bool running() const { return activeCount() > 0 || m_preparing > 0; }
    bool preparing() const { return m_preparing > 0; }
    int activeCount() const;
    int failedCount() const;
    int batchTotal() const;
    int batchDone() const;
    double fraction() const;
    QString summary() const;

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    /// Uploads files and folders (paths or `file:` URLs) into the upload folder (or `folder`), then adds them to the
    /// album `albumId` when one is given. Returns how many files were queued; 0 when a folder is among them: its files
    /// are found on a worker thread and queued when that is done (`preparing`, then a `message` with their number).
    Q_INVOKABLE int upload(const QVariantList &pathsOrUrls, const QString &albumId = {}, const QString &folder = {});
    /// The same with an album named by the user (command line `--album NAME`): an own album with this title, created
    /// when there is none.
    Q_INVOKABLE int uploadToAlbumNamed(const QStringList &paths, const QString &albumName, const QString &folder = {});
    Q_INVOKABLE void cancel(int row);
    Q_INVOKABLE void retry(int row);
    Q_INVOKABLE void cancelAll();
    Q_INVOKABLE void retryFailed();
    /// Removes finished, failed and cancelled rows.
    Q_INVOKABLE void clearFinished();
    /// Whether a local file is waiting or being uploaded.
    Q_INVOKABLE bool isQueued(const QString &localPath) const;
    /// Quits the app, after asking (`quitConfirmationRequested`) while uploads, a backup or an import run
    /// (`QuitGuard`): the question says which, and what happens to them.
    Q_INVOKABLE void requestQuit();
    QString quitQuestion() const;

    void shutdown();
    /// Where uploads asked for while no account was open (or the open one was signed out) are kept until they can
    /// be sent: a file of the app, next to the account list (they belong to no account's database yet). Read at once;
    /// entries whose files are gone are dropped with a `message`. The app's `Uploads` sets it itself; tests name one.
    void setPendingStorage(const QString &path);
    int pendingRequestCount() const { return int(m_pending.size()); }
    /// Without an `AppModel` (tests): the session uploads go through, as when the app opens an account.
    void setSession(Session *session);

    /// Where an upload asked for while another account (or none) was open goes when the open account changes.
    enum class Route { Send, Keep, Drop };
    /// `requestAccount` is empty when no account was open when it was asked for (it goes to the first one signed in).
    static Route route(const QString &requestAccount, const QString &openAccount, bool signedIn,
                       const QStringList &accounts);

Q_SIGNALS:
    void summaryChanged();
    /// A file is on the server now.
    void uploaded(const QString &localPath, qint64 fileId);
    /// Every file of a batch is through; `failed` of them did not make it.
    void batchFinished(int done, int failed);
    void message(const QString &text);
    /// Something is running and the user asked to quit: ask `question` (Quit / Cancel).
    void quitConfirmationRequested(const QString &question);
    void quitQuestionChanged();
    // To the worker
    void runRequested();

private:
    struct Job
    {
        int id = 0;
        /// Its row in the account's `uploadJob` table; 0 when it has none (done, cancelled, or it could not be
        /// written).
        qint64 rowId = 0;
        int batch = 0;
        QString localPath;
        QString name;
        QString folder;
        QString albumId;
        QString albumTitle;
        bool isVideo = false;
        State state = Waiting;
        qint64 size = 0;
        qint64 sent = 0;
        QString error;
        QString remotePath;
        FileId fileId = 0;
        /// The account the upload is for; it is sent only through a session of this account.
        QString accountId;
        QString databasePath;
        QPointer<Session> session;
        net::CancelTokenPtr cancel;
        /// The user cancelled it while it was being sent (as opposed to a quit or a removed account).
        bool cancelledByUser = false;
    };

    /// What dropped files and folders come to (found on a worker thread when a folder is among them).
    struct Prepared
    {
        std::vector<LocalFiles::UploadSource> sources;
        /// Files left out because the Nextcloud desktop client syncs their folder.
        int synced = 0;
    };
    static Prepared prepare(const QStringList &paths);

    struct Request
    {
        QStringList paths;
        QString albumId;
        QString albumName;
        QString folder;
        /// The account that was open (signed out) when it was asked for; empty when there was none.
        QString accountId;
    };

    int enqueue(Session *session, const QStringList &paths, const QString &albumId, const QString &folder);
    int addJobs(Session *session, const Prepared &prepared, const QString &albumId, const QString &folder);
    Session *openSession() const;
    void sessionChanged();
    /// Reads the account's unfinished uploads from its database into the list (once per row) and sends them on.
    void restore(Session *session);
    /// Runs `change` on the job's account queue: through its session, or a connection of its own when the session
    /// is closed. Database errors are logged, never thrown.
    void withQueue(const Job &job, const std::function<void(store::UploadQueueStore &)> &change);
    void dispatch();
    void onProgress(int id, qint64 sent, qint64 total);
    void onFinished(int id, qint64 fileId, const QString &remotePath, bool indexed, const QString &error, bool cancelled);
    void addToAlbum(Session *session, const QString &albumId, FileId fileId, const QString &remotePath);
    void addToAlbumLater(const Job &job, FileId fileId, const QString &remotePath);
    void flushPending();
    void loadPending();
    void savePending() const;
    /// An account is removed (before its files are deleted): its uploads stop, its database is closed.
    void accountRemoving(const QString &accountId);
    QStringList knownAccounts() const;
    int rowOf(int id) const;
    void changed(int row);

    QPointer<AppModel> m_app;
    QPointer<Session> m_ownSession; // setSession()
    int m_preparing = 0;
    bool m_shuttingDown = false;
    std::vector<Job> m_jobs;
    std::vector<Request> m_pending;
    QString m_pendingPath;
    QThread m_thread;
    UploadWorker *m_worker = nullptr;
    int m_nextId = 1;
    int m_batch = 0;
    int m_runningId = 0;
};

} // namespace ncp::core
