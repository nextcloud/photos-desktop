// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Manual uploads (SPEC §7.16, Apple §7.17): the transfers list the UI shows (progress per file, cancel, retry, a
// summary while uploads run) and the worker thread that sends one file at a time with `net::Uploader`. Destination:
// the Photos upload folder (`photosLocation`), or that folder and then an album. After an upload the new file goes into
// the local index (its properties fetched by file id), so it shows up before the next sync.
// Ported in spirit from photos-apple: PhotosCore/Uploads/UploadQueue.swift and TransfersIndicatorState.swift.

#pragma once

#include "LocalFiles.h"
#include "net/Http.h"

#include <QAbstractListModel>
#include <QPointer>
#include <QThread>

#include <memory>

namespace ncp::store {
class AccountStore;
}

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
    Q_PROPERTY(int activeCount READ activeCount NOTIFY summaryChanged)
    Q_PROPERTY(int failedCount READ failedCount NOTIFY summaryChanged)
    Q_PROPERTY(int batchTotal READ batchTotal NOTIFY summaryChanged)
    Q_PROPERTY(int batchDone READ batchDone NOTIFY summaryChanged)
    Q_PROPERTY(double fraction READ fraction NOTIFY summaryChanged)
    Q_PROPERTY(QString summary READ summary NOTIFY summaryChanged)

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
    bool running() const { return activeCount() > 0; }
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
    /// album `albumId` when one is given. Returns how many files were queued.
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

    void shutdown();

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
    // To the worker
    void runRequested();

private:
    struct Job
    {
        int id = 0;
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
    };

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
    void dispatch();
    void onProgress(int id, qint64 sent, qint64 total);
    void onFinished(int id, qint64 fileId, const QString &remotePath, bool indexed, const QString &error, bool cancelled);
    void addToAlbum(Session *session, const QString &albumId, FileId fileId, const QString &remotePath);
    void addToAlbumLater(const Job &job, FileId fileId, const QString &remotePath);
    void flushPending();
    /// An account is removed (before its files are deleted): its uploads stop, its database is closed.
    void accountRemoving(const QString &accountId);
    QStringList knownAccounts() const;
    int rowOf(int id) const;
    void changed(int row);

    QPointer<AppModel> m_app;
    std::vector<Job> m_jobs;
    std::vector<Request> m_pending;
    QThread m_thread;
    UploadWorker *m_worker = nullptr;
    int m_nextId = 1;
    int m_batch = 0;
    int m_runningId = 0;
};

} // namespace ncp::core
