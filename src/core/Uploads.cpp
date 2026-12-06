// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Uploads.h"

#include "AppModel.h"
#include "backup/LocalFiles.h"
#include "net/PhotosApi.h"
#include "net/Uploader.h"
#include "QuitGuard.h"
#include "Session.h"
#include "store/AccountStore.h"
#include "store/Outbox.h"
#include "store/UploadQueueStore.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QLoggingCategory>
#include <QSaveFile>
#include <QSemaphore>
#include <QtConcurrent/QtConcurrentRun>
#include <QTimer>
#include <QUrl>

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
    QuitGuard::add(this, [this] {
        return running() ? tr("Uploads are still running. They continue the next time you start Nextcloud Photos.")
                         : QString();
    });
    if (m_app) {
        connect(m_app, &AppModel::sessionChanged, this, &Uploads::sessionChanged);
        connect(m_app, &AppModel::accountsChanged, this, &Uploads::flushPending);
        connect(m_app, &AppModel::accountRemoving, this, &Uploads::accountRemoving);
        // An account that is open already: what its queue holds from the last run goes on.
        restore(m_app->session());
        // What was asked for while nobody was signed in, the last time the app ran.
        setPendingStorage(AppModel::dataRoot() + u"/pending-uploads.json"_s);
    }
}

Session *Uploads::openSession() const
{
    if (m_ownSession)
        return m_ownSession;
    return m_app ? m_app->session() : nullptr;
}

void Uploads::setSession(Session *session)
{
    m_ownSession = session;
    sessionChanged();
}

void Uploads::sessionChanged()
{
    // The worker keeps only the open account's database (a closed account's file may be deleted or replaced).
    Session *session = openSession();
    const QString keep = session ? session->databasePath() : QString();
    QMetaObject::invokeMethod(m_worker, [worker = m_worker, keep] { worker->dropStores(keep); });
    restore(session);
    flushPending();
}

void Uploads::withQueue(const Job &job, const std::function<void(store::UploadQueueStore &)> &change)
{
    if (job.rowId == 0)
        return;
    try {
        if (job.session) {
            store::UploadQueueStore queue(job.session->store().db());
            change(queue);
        } else if (knownAccounts().contains(job.accountId) && QFileInfo::exists(job.databasePath)) {
            // Its account was closed meanwhile (another one is shown): a connection of its own, as for the album add.
            store::AccountStore store(job.databasePath);
            store::UploadQueueStore queue(store.db());
            change(queue);
        }
    } catch (const store::SqlError &error) {
        // The list on screen is right; only what a restart would bring back may differ.
        qCWarning(lcUploads) << "could not update the upload queue:" << error.message();
    }
}

void Uploads::restore(Session *session)
{
    if (!session)
        return;
    std::vector<store::UploadQueueStore::Row> rows;
    try {
        rows = store::UploadQueueStore(session->store().db()).all();
    } catch (const store::SqlError &error) {
        qCWarning(lcUploads) << "could not read the upload queue:" << error.message();
        return;
    }
    const QString databasePath = session->databasePath();
    std::vector<Job> restored;
    for (const auto &row : rows) {
        const auto known = std::find_if(m_jobs.begin(), m_jobs.end(), [&](const Job &job) {
            return job.rowId == row.id && job.databasePath == databasePath;
        });
        if (known != m_jobs.end()) {
            // In the list already (its account was closed and is open again): it goes on through the new session.
            Job &job = *known;
            job.session = session;
            if (job.state == Failed && !row.failed) {
                if (activeCount() == 0)
                    ++m_batch;
                job.batch = m_batch;
                job.state = Waiting;
                job.sent = 0;
                job.error.clear();
                job.cancel = std::make_shared<net::CancelToken>();
                changed(int(known - m_jobs.begin()));
            }
            continue;
        }
        Job job;
        job.id = m_nextId++;
        job.rowId = row.id;
        job.localPath = row.localPath;
        job.name = row.name;
        job.folder = row.folder;
        job.albumId = row.albumId;
        job.albumTitle = row.albumTitle;
        job.isVideo = LocalFiles::isVideo(job.name);
        job.size = row.size;
        job.accountId = session->accountId();
        job.databasePath = databasePath;
        job.session = session;
        job.cancel = std::make_shared<net::CancelToken>();
        if (row.failed) {
            job.state = Failed;
            job.error = row.error;
        } else if (!QFileInfo::exists(job.localPath)) {
            // Deleted, moved or on a drive that is not connected since it was queued.
            job.state = Failed;
            job.error = tr("The file is no longer there.");
            withQueue(job, [&](store::UploadQueueStore &queue) { queue.setFailed(job.rowId, job.error); });
        }
        restored.push_back(std::move(job));
    }
    if (restored.empty()) {
        dispatch();
        return;
    }
    const bool resumes =
        std::any_of(restored.begin(), restored.end(), [](const Job &job) { return job.state == Waiting; });
    if (resumes && activeCount() == 0)
        ++m_batch;
    beginInsertRows({}, int(m_jobs.size()), int(m_jobs.size() + restored.size()) - 1);
    for (auto &job : restored) {
        if (job.state == Waiting)
            job.batch = m_batch;
        m_jobs.push_back(std::move(job));
    }
    endInsertRows();
    Q_EMIT summaryChanged();
    dispatch();
}

Uploads::~Uploads()
{
    shutdown();
}

void Uploads::shutdown()
{
    // What is cancelled from here on stays in the account's queue and goes on at the next start.
    m_shuttingDown = true;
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
    if (m_preparing > 0 && activeCount() == 0)
        return 0.0; // the last batch is through; the next one is not known yet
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
    if (activeCount() > 0)
        return tr("Uploading %1 of %2")
            .arg(QLocale().toString(std::min(batchDone() + 1, total)), QLocale().toString(total));
    if (m_preparing > 0)
        return tr("Preparing uploads…");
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
    Session *session = openSession();
    if (!session || session->signedOut()) {
        m_pending.push_back({paths, albumId, {}, folder, session ? session->accountId() : QString()});
        savePending();
        Q_EMIT message(tr("Sign in to your Nextcloud to upload."));
        return 0;
    }
    return enqueue(session, paths, albumId, folder);
}

int Uploads::uploadToAlbumNamed(const QStringList &paths, const QString &albumName, const QString &folder)
{
    Session *session = openSession();
    if (!session || session->signedOut()) {
        m_pending.push_back({paths, {}, albumName, folder, session ? session->accountId() : QString()});
        savePending();
        Q_EMIT message(tr("Sign in to your Nextcloud to upload."));
        return 0;
    }
    QString albumId;
    const QString name = albumName.trimmed();
    if (!name.isEmpty()) {
        try {
            for (const auto &album : session->store().albums(AlbumKind::Own)) {
                if (album.title.compare(name, Qt::CaseInsensitive) == 0 ||
                    album.name.compare(name, Qt::CaseInsensitive) == 0) {
                    albumId = album.id();
                    break;
                }
            }
        } catch (const store::SqlError &error) {
            Q_EMIT message(error.message());
            return 0;
        }
        // A new album is created first; the outbox sends in order, so the adds follow it.
        if (albumId.isEmpty())
            albumId = session->createAlbum(name);
        // The album could not be created (the session said why): nothing is uploaded to nowhere.
        if (albumId.isEmpty())
            return 0;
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
    if (m_ownSession)
        ids.append(m_ownSession->accountId());
    return ids;
}

void Uploads::flushPending()
{
    if (m_pending.empty())
        return;
    Session *session = openSession();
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
    // Before they are handed on: what is sent from here on is in its account's queue (or asked for again below).
    savePending();
    if (dropped > 0)
        Q_EMIT message(tr("%n upload(s) for a removed account were dropped.", nullptr, dropped));
    for (const auto &request : ready) {
        if (!request.albumName.isEmpty())
            uploadToAlbumNamed(request.paths, request.albumName, request.folder);
        else
            enqueue(session, request.paths, request.albumId, request.folder);
    }
}

void Uploads::setPendingStorage(const QString &path)
{
    m_pendingPath = path;
    loadPending();
}

void Uploads::loadPending()
{
    QFile file(m_pendingPath);
    if (m_pendingPath.isEmpty() || !file.open(QIODevice::ReadOnly))
        return;
    int gone = 0;
    for (const auto &value : QJsonDocument::fromJson(file.readAll()).array()) {
        const auto json = value.toObject();
        Request request;
        for (const auto &entry : json.value(u"paths"_s).toArray()) {
            // As they were asked for: paths or `file:` URLs.
            const QString path = entry.toString();
            const QUrl url(path);
            if (QFileInfo::exists(url.isLocalFile() ? url.toLocalFile() : path))
                request.paths.append(path);
            else
                ++gone;
        }
        if (request.paths.isEmpty())
            continue;
        request.albumId = json.value(u"albumId"_s).toString();
        request.albumName = json.value(u"albumName"_s).toString();
        request.folder = json.value(u"folder"_s).toString();
        request.accountId = json.value(u"accountId"_s).toString();
        m_pending.push_back(std::move(request));
    }
    file.close();
    if (gone > 0)
        savePending();
    // Once the window listens (this runs while the app starts): what was dropped, and on to an account that is open.
    QTimer::singleShot(0, this, [this, gone] {
        if (gone > 0)
            Q_EMIT message(tr("%n file(s) that waited for an upload are no longer on this computer and were left out.",
                              nullptr, gone));
        flushPending();
    });
}

void Uploads::savePending() const
{
    if (m_pendingPath.isEmpty())
        return;
    if (m_pending.empty()) {
        QFile::remove(m_pendingPath);
        return;
    }
    QJsonArray list;
    for (const auto &request : m_pending) {
        list.append(QJsonObject{{u"paths"_s, QJsonArray::fromStringList(request.paths)},
                                {u"albumId"_s, request.albumId},
                                {u"albumName"_s, request.albumName},
                                {u"folder"_s, request.folder},
                                {u"accountId"_s, request.accountId}});
    }
    QDir().mkpath(QFileInfo(m_pendingPath).absolutePath());
    QSaveFile file(m_pendingPath);
    if (!file.open(QIODevice::WriteOnly)) {
        qCWarning(lcUploads) << "could not keep the uploads that wait for a sign-in:" << file.errorString();
        return;
    }
    // The user's own: local paths and album names.
    file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    file.write(QJsonDocument(list).toJson(QJsonDocument::Compact));
    if (!file.commit())
        qCWarning(lcUploads) << "could not keep the uploads that wait for a sign-in:" << file.errorString();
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
        job.rowId = 0; // its queue goes with the account's database (a new one would count from 1 again)
    }
    std::erase_if(m_pending, [&](const Request &request) { return request.accountId == accountId; });
    savePending();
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

Uploads::Prepared Uploads::prepare(const QStringList &paths)
{
    Prepared prepared;
    prepared.sources = LocalFiles::expandForUpload(paths);
    // server-verify: files in a folder the Nextcloud desktop client syncs are its to upload, never this app's (SPEC §5.6).
    const QStringList syncFolders = backup::DesktopClient::syncFolders();
    prepared.synced = int(std::erase_if(prepared.sources, [&](const LocalFiles::UploadSource &source) {
        return !backup::DesktopClient::syncFolderOf(source.path, syncFolders).isEmpty();
    }));
    return prepared;
}

int Uploads::enqueue(Session *session, const QStringList &paths, const QString &albumId, const QString &folder)
{
    // Files only: nothing to walk, queued at once (callers show how many).
    if (!LocalFiles::hasFolder(paths))
        return addJobs(session, prepare(paths), albumId, folder);
    // A folder can hold tens of thousands of files: it is walked on a worker thread while the queue says "preparing";
    // the window stays usable.
    ++m_preparing;
    Q_EMIT summaryChanged();
    const QPointer<Session> guard(session);
    const QString accountId = session->accountId();
    QtConcurrent::run([paths] { return prepare(paths); }).then(this, [=, this](const Prepared &prepared) {
        --m_preparing;
        Session *open = guard;
        if (!open || open->signedOut()) {
            // Its account was closed meanwhile: asked again when that account is open (never into another one).
            m_pending.push_back({paths, albumId, {}, folder, accountId});
            savePending();
            Q_EMIT summaryChanged();
            flushPending();
            return;
        }
        const int count = addJobs(open, prepared, albumId, folder);
        Q_EMIT summaryChanged();
        if (count > 0)
            Q_EMIT message(tr("Uploading %n item(s)…", nullptr, count));
    });
    return 0;
}

int Uploads::addJobs(Session *session, const Prepared &prepared, const QString &albumId, const QString &folder)
{
    const auto &sources = prepared.sources;
    const int synced = prepared.synced;
    if (synced > 0)
        Q_EMIT message(
            tr("%n photo(s) or video(s) in folders that the Nextcloud desktop client syncs were left out: the "
               "desktop client uploads them.",
               "", synced));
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
    // Into the account's queue first, so a quit or a crash from here on loses none of them (SPEC §7.16).
    std::vector<store::UploadQueueStore::Row> rows;
    rows.reserve(sources.size());
    for (const auto &source : sources) {
        const QFileInfo info(source.path);
        store::UploadQueueStore::Row row;
        row.localPath = source.path;
        row.name = info.fileName();
        row.folder = source.subfolder.isEmpty() ? base : net::Uploader::joinPath(base, source.subfolder);
        row.albumId = albumId;
        row.albumTitle = albumTitle;
        row.size = info.size();
        rows.push_back(std::move(row));
    }
    try {
        store::UploadQueueStore(session->store().db()).add(rows);
    } catch (const store::SqlError &error) {
        // They are still uploaded now; only a restart would not know them (their rows keep id 0).
        qCWarning(lcUploads) << "could not store the upload queue:" << error.message();
        Q_EMIT message(tr("The uploads could not be saved for later (%1). They are lost if the app is closed before "
                          "they finish.")
                           .arg(error.message()));
    }
    beginInsertRows({}, int(m_jobs.size()), int(m_jobs.size() + rows.size()) - 1);
    for (const auto &row : rows) {
        Job job;
        job.id = m_nextId++;
        job.rowId = row.id;
        job.batch = m_batch;
        job.localPath = row.localPath;
        job.name = row.name;
        job.folder = row.folder;
        job.albumId = albumId;
        job.albumTitle = albumTitle;
        job.isVideo = LocalFiles::isVideo(job.name);
        job.size = row.size;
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
        const auto forget = [&] {
            withQueue(job, [&](store::UploadQueueStore &queue) { queue.remove({job.rowId}); });
            job.rowId = 0;
        };
        if (cancelled) {
            job.state = Cancelled;
            // The user's cancel takes it out of the queue; a quit (or a closed account) leaves it for the next start.
            if (job.cancelledByUser && !m_shuttingDown)
                forget();
        } else if (!error.isEmpty()) {
            job.state = Failed;
            job.error = error;
            withQueue(job, [&](store::UploadQueueStore &queue) { queue.setFailed(job.rowId, error); });
        } else {
            job.state = Done;
            job.sent = job.size;
            job.fileId = fileId;
            job.remotePath = remotePath;
            // The album add goes into the outbox before the upload leaves the queue: a crash in between sends the
            // file again (the uploader finds it there) rather than losing the add.
            if (!job.albumId.isEmpty() && job.session)
                addToAlbum(job.session, job.albumId, fileId, remotePath);
            else if (!job.albumId.isEmpty())
                addToAlbumLater(job, fileId, remotePath);
            forget();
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
        if (Session *open = openSession(); done > 0 && open)
            QMetaObject::invokeMethod(open, "syncRequested", Q_ARG(int, int(store::SyncEngine::Reconcile::IfDue)));
    }
    dispatch();
}

void Uploads::addToAlbum(Session *session, const QString &albumId, FileId fileId, const QString &remotePath)
{
    // In the index (the upload folder is a timeline folder, the usual case): the session's own path.
    try {
        if (session->store().item(fileId)) {
            session->addToAlbum(albumId, {fileId});
            return;
        }
    } catch (const store::SqlError &error) {
        Q_EMIT message(error.message());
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
        withQueue(job, [&](store::UploadQueueStore &queue) { queue.remove({job.rowId}); });
        job.rowId = 0;
        changed(row);
    } else if (job.state == Uploading && job.cancel) {
        job.cancelledByUser = true;
        job.cancel->cancel(); // the worker reports it as cancelled
    }
}

QString Uploads::quitQuestion() const
{
    return QuitGuard::question();
}

void Uploads::requestQuit()
{
    const QString question = QuitGuard::question();
    if (question.isEmpty()) {
        QCoreApplication::quit();
        return;
    }
    Q_EMIT quitQuestionChanged();
    Q_EMIT quitConfirmationRequested(question);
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
    job.cancelledByUser = false;
    // Only into the account the file was meant for: when another one is open now, it waits for a switch back.
    if (!job.session) {
        Session *open = openSession();
        if (open && !open->signedOut() && open->accountId() == job.accountId) {
            job.session = open;
        } else {
            job.state = Failed;
            job.error = knownAccounts().contains(job.accountId)
                            ? tr("Switch to the account of this upload to retry it.")
                            : tr("The account of this upload was removed.");
            changed(row);
            return;
        }
    }
    // Back in the account's queue (a cancelled one left it).
    if (job.rowId != 0) {
        withQueue(job, [&](store::UploadQueueStore &queue) { queue.setWaiting(job.rowId); });
    } else if (job.session) {
        try {
            std::vector<store::UploadQueueStore::Row> rows(1);
            rows[0].localPath = job.localPath;
            rows[0].name = job.name;
            rows[0].folder = job.folder;
            rows[0].albumId = job.albumId;
            rows[0].albumTitle = job.albumTitle;
            rows[0].size = job.size;
            store::UploadQueueStore(job.session->store().db()).add(rows);
            job.rowId = rows[0].id;
        } catch (const store::SqlError &error) {
            qCWarning(lcUploads) << "could not store the upload queue:" << error.message();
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
            const Job &job = m_jobs[size_t(row)];
            withQueue(job, [&](store::UploadQueueStore &queue) { queue.remove({job.rowId}); });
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
