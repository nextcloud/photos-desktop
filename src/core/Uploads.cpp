// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Uploads.h"

#include "AppModel.h"
#include "Session.h"
#include "backup/LocalFiles.h"
#include "net/PhotosApi.h"
#include "net/Uploader.h"
#include "store/AccountStore.h"
#include "store/Outbox.h"

#include <QElapsedTimer>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QSemaphore>

#include <algorithm>

Q_LOGGING_CATEGORY(lcUploads, "ncp.uploads")

using namespace Qt::StringLiterals;

namespace ncp::core {

// MARK: - Worker

UploadWorker::UploadWorker() = default;
UploadWorker::~UploadWorker() = default;

void UploadWorker::dropStores(const QString &keepPath)
{
    std::erase_if(m_stores, [&](const auto &entry) { return entry.first != keepPath; });
}

store::AccountStore &UploadWorker::storeFor(const QString &path)
{
    auto &store = m_stores[path];
    if (!store)
        store = std::make_unique<store::AccountStore>(path);
    return *store;
}

static bool isBelow(const QString &path, const QStringList &folders)
{
    for (QString folder : folders) {
        if (folder.isEmpty() || folder == u"/")
            return true;
        if (!folder.endsWith(u'/'))
            folder += u'/';
        if (path.startsWith(folder))
            return true;
    }
    return false;
}

void UploadWorker::run(const UploadTask &task)
{
    const QFileInfo info(task.localPath);
    std::optional<qint64> modified;
    if (info.lastModified().isValid())
        modified = info.lastModified().toSecsSinceEpoch();
    net::Uploader uploader(task.connection, task.cancel);
    QElapsedTimer throttle;
    throttle.start();
    try {
        const auto uploaded = uploader.upload(task.localPath, task.folder, task.name, modified, [&](qint64 sent, qint64 total) {
            if (sent == total || throttle.elapsed() >= 120) {
                throttle.restart();
                Q_EMIT progress(task.id, sent, total);
            }
        });
        // Into the local index right away, so the photo is in the timeline before the next sync (SPEC §7.16).
        bool indexed = false;
        if (isBelow(uploaded.path, task.sourceFolders)) {
            try {
                const net::PhotosApi api(task.connection);
                const auto items = api.items({uploaded.fileId}, task.indexProperties);
                if (!items.empty()) {
                    storeFor(task.databasePath).upsert(items);
                    indexed = true;
                }
            } catch (const std::exception &error) {
                // The next sync picks it up.
                qCInfo(lcUploads) << "could not index an upload:" << error.what();
            }
        }
        Q_EMIT finished(task.id, uploaded.fileId, uploaded.path, indexed, {}, false);
    } catch (const net::NetworkError &error) {
        const bool cancelled = error.kind() == net::NetworkError::Kind::Cancelled;
        Q_EMIT finished(task.id, 0, {}, false, error.description(), cancelled);
    } catch (const std::exception &error) {
        Q_EMIT finished(task.id, 0, {}, false, QString::fromLocal8Bit(error.what()), false);
    }
}

// MARK: - Model

Uploads::Uploads(AppModel *app, QObject *parent)
    : QAbstractListModel(parent)
    , m_app(app)
{
    m_worker = new UploadWorker;
    m_worker->moveToThread(&m_thread);
    connect(&m_thread, &QThread::finished, m_worker, &QObject::deleteLater);
    connect(m_worker, &UploadWorker::progress, this, &Uploads::onProgress);
    connect(m_worker, &UploadWorker::finished, this, &Uploads::onFinished);
    m_thread.setObjectName(u"Uploads"_s);
    m_thread.start();
    if (m_app) {
        connect(m_app, &AppModel::sessionChanged, this, [this] {
            // The worker keeps only the open account's database (a closed account's file may be deleted or replaced).
            Session *session = m_app->session();
            const QString keep = session ? session->databasePath() : QString();
            QMetaObject::invokeMethod(m_worker, [worker = m_worker, keep] { worker->dropStores(keep); });
            flushPending();
        });
        connect(m_app, &AppModel::accountsChanged, this, &Uploads::flushPending);
        connect(m_app, &AppModel::accountRemoving, this, &Uploads::accountRemoving);
    }
}

Uploads::~Uploads()
{
    shutdown();
}

void Uploads::shutdown()
{
    for (auto &job : m_jobs) {
        if (job.cancel && (job.state == Waiting || job.state == Uploading))
            job.cancel->cancel();
    }
    if (m_thread.isRunning()) {
        m_thread.quit();
        m_thread.wait(10'000);
    }
}

int Uploads::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_jobs.size());
}

QHash<int, QByteArray> Uploads::roleNames() const
{
    return {{IdRole, "jobId"},         {NameRole, "name"},         {LocalPathRole, "localPath"}, {FolderRole, "folder"},
            {StateRole, "status"},      {ProgressRole, "progress"}, {SizeRole, "size"},           {ErrorRole, "error"},
            {AlbumTitleRole, "albumTitle"}, {RemotePathRole, "remotePath"}, {FileIdRole, "fileId"}, {IsVideoRole, "isVideo"}};
}

QVariant Uploads::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= int(m_jobs.size()))
        return {};
    const Job &job = m_jobs[size_t(index.row())];
    switch (role) {
    case IdRole:
        return job.id;
    case NameRole:
        return job.name;
    case LocalPathRole:
        return job.localPath;
    case FolderRole:
        return job.folder;
    case StateRole:
        return int(job.state);
    case ProgressRole:
        return job.state == Done ? 1.0 : job.size > 0 ? double(job.sent) / double(job.size) : 0.0;
    case SizeRole:
        return double(job.size);
    case ErrorRole:
        return job.error;
    case AlbumTitleRole:
        return job.albumTitle;
    case RemotePathRole:
        return job.remotePath;
    case FileIdRole:
        return job.fileId;
    case IsVideoRole:
        return job.isVideo;
    }
    return {};
}

int Uploads::activeCount() const
{
    return int(std::count_if(m_jobs.begin(), m_jobs.end(), [](const Job &j) { return j.state == Waiting || j.state == Uploading; }));
}

int Uploads::failedCount() const
{
    return int(std::count_if(m_jobs.begin(), m_jobs.end(), [](const Job &j) { return j.state == Failed; }));
}

int Uploads::batchTotal() const
{
    return int(std::count_if(m_jobs.begin(), m_jobs.end(),
                             [this](const Job &j) { return j.batch == m_batch && j.state != Cancelled; }));
}

int Uploads::batchDone() const
{
    return int(std::count_if(m_jobs.begin(), m_jobs.end(),
                             [this](const Job &j) { return j.batch == m_batch && (j.state == Done || j.state == Failed); }));
}

double Uploads::fraction() const
{
    qint64 total = 0, sent = 0;
    for (const auto &job : m_jobs) {
        if (job.batch != m_batch || job.state == Cancelled)
            continue;
        total += std::max<qint64>(job.size, 1);
        sent += job.state == Done || job.state == Failed ? std::max<qint64>(job.size, 1) : job.sent;
    }
    return total > 0 ? double(sent) / double(total) : 0.0;
}

QString Uploads::summary() const
{
    const int total = batchTotal();
    if (running())
        return tr("Uploading %1 of %2").arg(std::min(batchDone() + 1, total)).arg(total);
    if (const int failed = failedCount())
        return tr("%n upload(s) failed", nullptr, failed);
    const int done = int(std::count_if(m_jobs.begin(), m_jobs.end(), [this](const Job &j) { return j.batch == m_batch && j.state == Done; }));
    if (done > 0)
        return tr("Uploaded %n item(s)", nullptr, done);
    return {};
}

int Uploads::rowOf(int id) const
{
    for (size_t i = 0; i < m_jobs.size(); ++i) {
        if (m_jobs[i].id == id)
            return int(i);
    }
    return -1;
}

void Uploads::changed(int row)
{
    if (row >= 0) {
        const QModelIndex index = this->index(row);
        Q_EMIT dataChanged(index, index);
    }
    Q_EMIT summaryChanged();
}

int Uploads::upload(const QVariantList &pathsOrUrls, const QString &albumId, const QString &folder)
{
    QStringList paths;
    for (const auto &value : pathsOrUrls)
        paths.append(value.typeId() == QMetaType::QUrl ? value.toUrl().toString() : value.toString());
    Session *session = m_app ? m_app->session() : nullptr;
    if (!session || session->signedOut()) {
        m_pending.push_back({paths, albumId, {}, folder, session ? session->accountId() : QString()});
        Q_EMIT message(tr("Sign in to your Nextcloud to upload."));
        return 0;
    }
    return enqueue(session, paths, albumId, folder);
}

int Uploads::uploadToAlbumNamed(const QStringList &paths, const QString &albumName, const QString &folder)
{
    Session *session = m_app ? m_app->session() : nullptr;
    if (!session || session->signedOut()) {
        m_pending.push_back({paths, {}, albumName, folder, session ? session->accountId() : QString()});
        Q_EMIT message(tr("Sign in to your Nextcloud to upload."));
        return 0;
    }
    QString albumId;
    const QString name = albumName.trimmed();
    if (!name.isEmpty()) {
        for (const auto &album : session->store().albums(AlbumKind::Own)) {
            if (album.title.compare(name, Qt::CaseInsensitive) == 0 || album.name.compare(name, Qt::CaseInsensitive) == 0) {
                albumId = album.id();
                break;
            }
        }
        // A new album is created first; the outbox sends in order, so the adds follow it.
        if (albumId.isEmpty())
            albumId = session->createAlbum(name);
    }
    return enqueue(session, paths, albumId, folder);
}

Uploads::Route Uploads::route(const QString &requestAccount, const QString &openAccount, bool signedIn,
                              const QStringList &accounts)
{
    if (!requestAccount.isEmpty() && !accounts.contains(requestAccount))
        return Route::Drop; // its account was removed
    if (openAccount.isEmpty() || !signedIn)
        return Route::Keep;
    // Never into another account than the one that was open when it was asked for.
    return requestAccount.isEmpty() || requestAccount == openAccount ? Route::Send : Route::Keep;
}

QStringList Uploads::knownAccounts() const
{
    QStringList ids;
    if (m_app) {
        for (const auto &account : m_app->accountList())
            ids.append(account.toMap().value(u"id"_s).toString());
    }
    return ids;
}

void Uploads::flushPending()
{
    if (m_pending.empty())
        return;
    Session *session = m_app ? m_app->session() : nullptr;
    const QString open = session ? session->accountId() : QString();
    const bool signedIn = session && !session->signedOut();
    const QStringList accounts = knownAccounts();
    std::vector<Request> ready, kept;
    int dropped = 0;
    for (auto &request : std::exchange(m_pending, {})) {
        switch (route(request.accountId, open, signedIn, accounts)) {
        case Route::Send:
            ready.push_back(std::move(request));
            break;
        case Route::Keep:
            kept.push_back(std::move(request));
            break;
        case Route::Drop:
            dropped += int(request.paths.size());
            break;
        }
    }
    m_pending = std::move(kept);
    if (dropped > 0)
        Q_EMIT message(tr("%n upload(s) for a removed account were dropped.", nullptr, dropped));
    for (const auto &request : ready) {
        if (!request.albumName.isEmpty())
            uploadToAlbumNamed(request.paths, request.albumName, request.folder);
        else
            enqueue(session, request.paths, request.albumId, request.folder);
    }
}

void Uploads::accountRemoving(const QString &accountId)
{
    // Uploads of the account stop; requests waiting for it go.
    for (int row = 0; row < int(m_jobs.size()); ++row) {
        Job &job = m_jobs[size_t(row)];
        if (job.accountId != accountId)
            continue;
        if (job.state == Waiting) {
            job.state = Cancelled;
            changed(row);
        } else if (job.state == Uploading && job.cancel) {
            job.cancel->cancel();
        }
        job.session = nullptr;
    }
    std::erase_if(m_pending, [&](const Request &request) { return request.accountId == accountId; });
    // Its database is deleted next: the worker closes its connections first (Windows cannot delete an open file; on
    // Linux a re-added account would get the deleted file). After the running upload, which was just cancelled; not
    // waited for longer than a few seconds.
    if (!m_thread.isRunning())
        return;
    auto closed = std::make_shared<QSemaphore>();
    QMetaObject::invokeMethod(m_worker, [worker = m_worker, closed] {
        worker->dropStores();
        closed->release();
    });
    if (!closed->tryAcquire(1, 5000))
        qCWarning(lcUploads) << "the upload worker did not close the removed account's database in time";
}

int Uploads::enqueue(Session *session, const QStringList &paths, const QString &albumId, const QString &folder)
{
    auto sources = LocalFiles::expandForUpload(paths);
    // server-verify: files in a folder the Nextcloud desktop client syncs are its to upload, never this app's (SPEC §5.6).
    const QStringList syncFolders = backup::DesktopClient::syncFolders();
    const auto synced = std::erase_if(sources, [&](const LocalFiles::UploadSource &source) {
        return !backup::DesktopClient::syncFolderOf(source.path, syncFolders).isEmpty();
    });
    if (synced > 0)
        Q_EMIT message(tr("%n photo(s) or video(s) in folders that the Nextcloud desktop client syncs were left out: the "
                          "desktop client uploads them.", "", int(synced)));
    if (sources.empty()) {
        if (synced == 0)
            Q_EMIT message(tr("There are no photos or videos to upload."));
        return 0;
    }
    QString base = folder;
    if (base.isEmpty())
        base = session->features().userConfig.photosLocation;
    if (base.isEmpty())
        base = u"/Photos"_s;
    QString albumTitle;
    if (!albumId.isEmpty()) {
        const auto album = session->album(albumId);
        albumTitle = album.value(u"title"_s).toString();
        if (albumTitle.isEmpty())
            albumTitle = albumId.section(u':', 1);
    }
    // A new batch when nothing runs (the summary counts "3 of 10" per batch).
    if (activeCount() == 0)
        ++m_batch;
    beginInsertRows({}, int(m_jobs.size()), int(m_jobs.size() + sources.size()) - 1);
    for (const auto &source : sources) {
        const QFileInfo info(source.path);
        Job job;
        job.id = m_nextId++;
        job.batch = m_batch;
        job.localPath = source.path;
        job.name = info.fileName();
        job.folder = source.subfolder.isEmpty() ? base : net::Uploader::joinPath(base, source.subfolder);
        job.albumId = albumId;
        job.albumTitle = albumTitle;
        job.isVideo = LocalFiles::isVideo(job.name);
        job.size = info.size();
        job.accountId = session->accountId();
        job.databasePath = session->databasePath();
        job.session = session;
        job.cancel = std::make_shared<net::CancelToken>();
        m_jobs.push_back(std::move(job));
    }
    endInsertRows();
    Q_EMIT summaryChanged();
    dispatch();
    return int(sources.size());
}

void Uploads::dispatch()
{
    if (m_runningId != 0)
        return;
    for (size_t row = 0; row < m_jobs.size(); ++row) {
        Job &job = m_jobs[row];
        if (job.state != Waiting)
            continue;
        Session *session = job.session;
        if (!session || session->signedOut()) {
            job.state = Failed;
            job.error = session ? tr("Signed out") : tr("Its account was closed");
            changed(int(row));
            continue;
        }
        UploadTask task;
        task.id = job.id;
        task.localPath = job.localPath;
        task.folder = job.folder;
        task.name = job.name;
        task.connection = session->connection();
        task.databasePath = session->databasePath();
        const auto &features = session->features();
        task.sourceFolders = features.userConfig.photosSourceFolders;
        task.indexProperties = dav::prop::mediaIndex();
        if (features.has(ServerFeature::PlaceCountry))
            task.indexProperties.append(dav::prop::metadataPlaceCountry);
        if (features.has(ServerFeature::Captions))
            task.indexProperties.append(dav::prop::metadataCaption);
        if (features.has(ServerFeature::MediaDuration))
            task.indexProperties.append(dav::prop::metadataDuration);
        task.cancel = job.cancel;
        job.state = Uploading;
        job.sent = 0;
        job.error.clear();
        m_runningId = job.id;
        changed(int(row));
        QMetaObject::invokeMethod(m_worker, [worker = m_worker, task] { worker->run(task); });
        return;
    }
}

void Uploads::onProgress(int id, qint64 sent, qint64 total)
{
    const int row = rowOf(id);
    if (row < 0)
        return;
    Job &job = m_jobs[size_t(row)];
    if (job.state != Uploading)
        return;
    job.sent = sent;
    if (total > 0)
        job.size = total;
    changed(row);
}

void Uploads::onFinished(int id, qint64 fileId, const QString &remotePath, bool indexed, const QString &error, bool cancelled)
{
    Q_UNUSED(indexed)
    if (m_runningId == id)
        m_runningId = 0;
    const int row = rowOf(id);
    if (row >= 0) {
        Job &job = m_jobs[size_t(row)];
        if (cancelled) {
            job.state = Cancelled;
        } else if (!error.isEmpty()) {
            job.state = Failed;
            job.error = error;
        } else {
            job.state = Done;
            job.sent = job.size;
            job.fileId = fileId;
            job.remotePath = remotePath;
            if (!job.albumId.isEmpty() && job.session)
                addToAlbum(job.session, job.albumId, fileId, remotePath);
            else if (!job.albumId.isEmpty())
                addToAlbumLater(job, fileId, remotePath);
            Q_EMIT uploaded(job.localPath, fileId);
        }
        changed(row);
    }
    if (activeCount() == 0) {
        int done = 0, failed = 0;
        for (const auto &job : m_jobs) {
            if (job.batch != m_batch)
                continue;
            done += job.state == Done;
            failed += job.state == Failed;
        }
        if (done + failed > 0)
            Q_EMIT batchFinished(done, failed);
        // Pick up what the server derived from the new files (places, previews) soon.
        if (done > 0 && m_app && m_app->session())
            QMetaObject::invokeMethod(m_app->session(), "syncRequested", Q_ARG(int, int(store::SyncEngine::Reconcile::IfDue)));
    }
    dispatch();
}

void Uploads::addToAlbum(Session *session, const QString &albumId, FileId fileId, const QString &remotePath)
{
    // In the index (the upload folder is a timeline folder, the usual case): the session's own path.
    if (session->store().item(fileId)) {
        session->addToAlbum(albumId, {fileId});
        return;
    }
    store::PendingOperation op;
    op.kind = store::PendingOperation::Kind::AlbumAdd;
    op.fileId = fileId;
    op.path = remotePath;
    op.payload[u"albumId"_s] = albumId;
    op.payload[u"userPath"_s] = remotePath;
    try {
        store::OutboxQueue::enqueue(session->store(), op);
    } catch (const store::SqlError &error) {
        Q_EMIT message(error.message());
        return;
    }
    QMetaObject::invokeMethod(session, "outboxRunRequested");
}

void Uploads::addToAlbumLater(const Job &job, FileId fileId, const QString &remotePath)
{
    // Its account was closed while it uploaded: the album add waits in that account's outbox for its next session.
    if (!knownAccounts().contains(job.accountId) || !QFileInfo::exists(job.databasePath))
        return;
    store::PendingOperation op;
    op.kind = store::PendingOperation::Kind::AlbumAdd;
    op.fileId = fileId;
    op.path = remotePath;
    op.payload[u"albumId"_s] = job.albumId;
    op.payload[u"userPath"_s] = remotePath;
    try {
        store::AccountStore store(job.databasePath);
        store::OutboxQueue::enqueue(store, op);
    } catch (const store::SqlError &error) {
        Q_EMIT message(error.message());
    }
}

void Uploads::cancel(int row)
{
    if (row < 0 || row >= int(m_jobs.size()))
        return;
    Job &job = m_jobs[size_t(row)];
    if (job.state == Waiting) {
        job.state = Cancelled;
        changed(row);
    } else if (job.state == Uploading && job.cancel) {
        job.cancel->cancel(); // the worker reports it as cancelled
    }
}

void Uploads::retry(int row)
{
    if (row < 0 || row >= int(m_jobs.size()))
        return;
    Job &job = m_jobs[size_t(row)];
    if (job.state != Failed && job.state != Cancelled)
        return;
    if (activeCount() == 0)
        ++m_batch;
    job.batch = m_batch;
    job.state = Waiting;
    job.sent = 0;
    job.error.clear();
    job.cancel = std::make_shared<net::CancelToken>();
    // Only into the account the file was meant for: when another one is open now, it waits for a switch back.
    if (!job.session && m_app) {
        Session *open = m_app->session();
        if (open && !open->signedOut() && open->accountId() == job.accountId) {
            job.session = open;
        } else {
            job.state = Failed;
            job.error = knownAccounts().contains(job.accountId) ? tr("Switch to the account of this upload to retry it.")
                                                                : tr("The account of this upload was removed.");
            changed(row);
            return;
        }
    }
    changed(row);
    dispatch();
}

void Uploads::cancelAll()
{
    for (int row = 0; row < int(m_jobs.size()); ++row)
        cancel(row);
}

void Uploads::retryFailed()
{
    for (int row = 0; row < int(m_jobs.size()); ++row) {
        if (m_jobs[size_t(row)].state == Failed)
            retry(row);
    }
}

void Uploads::clearFinished()
{
    for (int row = int(m_jobs.size()) - 1; row >= 0; --row) {
        const State state = m_jobs[size_t(row)].state;
        if (state == Done || state == Failed || state == Cancelled) {
            beginRemoveRows({}, row, row);
            m_jobs.erase(m_jobs.begin() + row);
            endRemoveRows();
        }
    }
    Q_EMIT summaryChanged();
}

bool Uploads::isQueued(const QString &localPath) const
{
    return std::any_of(m_jobs.begin(), m_jobs.end(), [&](const Job &j) {
        return j.localPath == localPath && (j.state == Waiting || j.state == Uploading);
    });
}

} // namespace ncp::core
