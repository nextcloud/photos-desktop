// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "OfflineFiles.h"
#include "SmartOfflineManager.h" // memory-perf: metered connections

#include "net/PhotosApi.h"
#include "store/AccountStore.h"
#include "store/OfflineStore.h"
#include "store/Sqlite.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QSettings>
#include <QUuid>
#include <QNetworkInformation>
#include <QtConcurrent/QtConcurrentRun>

Q_LOGGING_CATEGORY(lcOffline, "ncp.offline")

using namespace Qt::StringLiterals;

namespace ncp::core {

namespace Offline = store::Offline;
using net::NetworkError;

namespace {

QString etagHash(const QString &etag)
{
    return QString::fromLatin1(QCryptographicHash::hash(etag.toUtf8(), QCryptographicHash::Md5).toHex().left(10));
}

/// Kept previews end in this; everything else is an original.
const QString previewSuffix = u"-4096.img"_s;

/// The name a kept file of an item has in the Offline folder.
QString fileName(const MediaItem &item, bool original)
{
    const QString base = QString::number(item.fileId) + u'-' + etagHash(item.etag);
    if (!original)
        return base + previewSuffix;
    const QString suffix = QFileInfo(item.name).suffix();
    return suffix.isEmpty() ? base : base + u'.' + suffix.toLower();
}

const char *keepOriginalsKey = "offline/keepOriginals";

} // namespace

/// Runs on the offline thread: reads pinned collections from the server, downloads, removes.
class OfflineWorker : public QObject
{
    Q_OBJECT
public:
    OfflineWorker(QString databasePath, QString directory, net::ServerConnection connection)
        : m_databasePath(std::move(databasePath))
        , m_directory(std::move(directory))
        , m_connection(std::move(connection))
        , m_cancel(std::make_shared<net::CancelToken>())
    {
    }

    void cancel() { m_cancel->cancel(); }
    void setConnection(const net::ServerConnection &connection) { m_connection = connection; }

public Q_SLOTS:
    void runPass(bool full, bool keepOriginals)
    {
        m_cancel->reset();
        int downloaded = 0, failed = 0;
        QString lastError;
        try {
            QDir().mkpath(m_directory);
            bool verified = full ? refreshPinned() : Offline::allPinnedContentKnown(store());
            const auto wanted = Offline::wantedFiles(store());
            const QList<FileId> ids(wanted.cbegin(), wanted.cend());
            const net::DavClient dav(m_connection, m_cancel);
            const net::PhotosApi api(m_connection, m_cancel);
            int done = 0;
            for (const auto fileId : ids) {
                if (m_cancel->isCancelled())
                    break;
                ++done;
                const auto item = store().anyItem(fileId);
                if (!item)
                    continue;
                const bool original = keepOriginals || item->kind == MediaKind::Video;
                const QString name = fileName(*item, original);
                const auto kept = Offline::file(store(), fileId);
                if (kept && kept->etag == item->etag && kept->localPath == name &&
                    QFileInfo::exists(QDir(m_directory).filePath(name)))
                    continue;
                Q_EMIT progress(done, int(ids.size()), {});
                const QString target = QDir(m_directory).filePath(name);
                try {
                    const QUrl url = original ? m_connection.originalUrl(item->path)
                                              : api.previewUrl(item->fileId, 4096, item->etag);
                    dav.download(url, target);
                } catch (const NetworkError &error) {
                    if (error.kind() == NetworkError::Kind::Cancelled)
                        break;
                    if (error.kind() == NetworkError::Kind::Unauthorized) {
                        Q_EMIT unauthorized();
                        break;
                    }
                    ++failed;
                    lastError = error.description();
                    qCWarning(lcOffline) << "download failed:" << error.description();
                    if (error.isTransient())
                        break; // offline: try again with the next pass
                    continue;
                }
                Offline::putFile(store(), {fileId, item->etag, name, QFileInfo(target).size(),
                                           double(QDateTime::currentSecsSinceEpoch())});
                if (kept && kept->localPath != name)
                    QFile::remove(QDir(m_directory).filePath(kept->localPath));
                ++downloaded;
            }
            if (failed > 0)
                verified = false;
            // Files no pin wants any more, only when every pin's content is known (rows merely missing locally must
            // never cost the downloaded files).
            if (verified && !m_cancel->isCancelled()) {
                QList<FileId> stale;
                for (const auto &file : Offline::files(store())) {
                    if (!wanted.contains(file.fileId)) {
                        QFile::remove(QDir(m_directory).filePath(file.localPath));
                        stale << file.fileId;
                    }
                }
                Offline::removeFiles(store(), stale);
            }
        } catch (const store::SqlError &error) {
            qCWarning(lcOffline) << "database error:" << error.message();
            lastError = error.message();
        }
        Q_EMIT passFinished(downloaded, failed, lastError);
    }

    /// Removes every pin and kept file. Queued behind a running pass (cancelled first), so the pass cannot write a
    /// file or a row after the removal.
    void removeAll()
    {
        QString error;
        try {
            Offline::removeAll(store());
            QDir(m_directory).removeRecursively();
        } catch (const store::SqlError &sqlError) {
            error = sqlError.message();
        }
        Q_EMIT removedAll(error);
    }

Q_SIGNALS:
    void progress(int done, int total, const QString &error);
    void passFinished(int downloaded, int failed, const QString &error);
    void unauthorized();
    /// `error` is empty on success.
    void removedAll(const QString &error);

private:
    store::AccountStore &store()
    {
        if (!m_store)
            m_store = std::make_unique<store::AccountStore>(m_databasePath);
        return *m_store;
    }

    /// Reads the content of every pinned album and place from the server. True when all of them answered.
    bool refreshPinned()
    {
        bool verified = true;
        const net::PhotosApi api(m_connection, m_cancel);
        std::optional<QSet<QString>> serverAlbums;
        for (const auto &pinId : Offline::pinIds(store())) {
            if (m_cancel->isCancelled())
                return false;
            const QString kind = pinId.section(u':', 0, 0);
            const QString key = pinId.section(u':', 1);
            try {
                if (kind == u"album") {
                    auto album = store().album(key);
                    if (!album) {
                        // Not in the local list: deleted on the server, or not known here yet? The server decides.
                        if (!serverAlbums) {
                            QSet<QString> names;
                            for (const auto albumKind : {AlbumKind::Own, AlbumKind::Shared}) {
                                for (const auto &a : api.listAlbums(albumKind, false))
                                    names.insert(a.id());
                            }
                            serverAlbums = names;
                        }
                        if (!serverAlbums->contains(key)) {
                            Offline::unpin(store(), pinId);
                            continue;
                        }
                        verified = false;
                        continue;
                    }
                    std::vector<store::AccountStore::AlbumChild> children;
                    for (auto &child : api.albumContent(*album))
                        children.push_back({child.item, child.childName, child.origin, child.ownerPath});
                    // Album changes still queued in the outbox win (as in SyncEngine::refreshAlbumContent).
                    const bool pending = store()
                                             .db()
                                             .scalar(u"SELECT 1 FROM operation WHERE kind IN ('albumAdd','albumRemove') "
                                                     u"AND json_extract(payload, '$.albumId') = ? LIMIT 1"_s,
                                                     {key})
                                             .has_value();
                    if (!pending)
                        store().replaceAlbumContent(key, children);
                } else if (kind == u"place") {
                    std::vector<MediaItem> items;
                    for (auto &child : api.placeContent(key))
                        items.push_back(child.item);
                    store().replacePlaceContent(key, items);
                }
            } catch (const NetworkError &error) {
                if (error.kind() == NetworkError::Kind::NotFound && kind == u"album") {
                    store().removeAlbum(key);
                    Offline::unpin(store(), pinId);
                    continue;
                }
                if (error.kind() == NetworkError::Kind::Unauthorized)
                    Q_EMIT unauthorized();
                verified = false;
            }
        }
        return verified;
    }

    QString m_databasePath;
    QString m_directory;
    net::ServerConnection m_connection;
    net::CancelTokenPtr m_cancel;
    std::unique_ptr<store::AccountStore> m_store;
};

// MARK: - OfflineFiles

OfflineFiles::OfflineFiles(store::AccountStore &store, QString databasePath, QString directory,
                           net::ServerConnection connection, QObject *parent)
    : QObject(parent)
    , m_store(store)
    , m_databasePath(std::move(databasePath))
    , m_directory(std::move(directory))
    , m_connection(std::move(connection))
{
    m_keepOriginals = QSettings().value(QLatin1StringView(keepOriginalsKey), true).toBool();
    m_localPass.setSingleShot(true);
    m_localPass.setInterval(2500);
    connect(&m_localPass, &QTimer::timeout, this, [this] { automaticPass(false); }); // memory-perf
    m_reload.setSingleShot(true);
    m_reload.setInterval(250);
    connect(&m_reload, &QTimer::timeout, this, &OfflineFiles::reloadState);
    connect(&store::ChangeHub::instance(), &store::ChangeHub::tablesChanged, this,
            [this](const QString &path, const QSet<QString> &tables) {
                if (path != m_databasePath)
                    return;
                if (tables.contains(u"offlinePin"_s) || tables.contains(u"offlinePinItem"_s) ||
                    tables.contains(u"offlineFile"_s) || tables.contains(u"album"_s))
                    m_reload.start();
                // An album or place changed: keep its offline copy in sync.
                if (!m_pinned.isEmpty() &&
                    (tables.contains(u"albumItem"_s) || tables.contains(u"placeItem"_s) || tables.contains(u"media"_s)))
                    m_localPass.start();
            });
    reloadState();
}

OfflineFiles::~OfflineFiles()
{
    shutdown();
}

void OfflineFiles::start()
{
    if (m_started)
        return;
    m_started = true;
    m_worker = new OfflineWorker(m_databasePath, m_directory, m_connection);
    m_worker->moveToThread(&m_thread);
    connect(&m_thread, &QThread::finished, m_worker, &QObject::deleteLater);
    connect(this, &OfflineFiles::passRequested, m_worker, &OfflineWorker::runPass);
    connect(m_worker, &OfflineWorker::progress, this, &OfflineFiles::onProgress);
    connect(m_worker, &OfflineWorker::passFinished, this, &OfflineFiles::onPassFinished);
    connect(m_worker, &OfflineWorker::unauthorized, this, &OfflineFiles::unauthorized);
    connect(m_worker, &OfflineWorker::removedAll, this, [this](const QString &error) {
        Q_EMIT message(error.isEmpty() ? tr("Offline files were removed.") : error);
        reloadState();
    });
    m_thread.setObjectName(u"Offline"_s);
    m_thread.start(QThread::LowPriority);
    // Keep pinned albums in sync: shortly after start, then every 30 minutes.
    m_periodic.setInterval(30 * 60 * 1000);
    connect(&m_periodic, &QTimer::timeout, this, [this] { automaticPass(true); }); // memory-perf
    m_periodic.start();
    QTimer::singleShot(5000, this, [this] { automaticPass(true); }); // memory-perf
    // memory-perf: what a metered connection held back.
    if (QNetworkInformation::loadBackendByFeatures(QNetworkInformation::Feature::Metered)) {
        connect(QNetworkInformation::instance(), &QNetworkInformation::isMeteredChanged, this, [this](bool metered) {
            if (!metered && m_heldBack)
                automaticPass(true);
        });
    }
}

void OfflineFiles::automaticPass(bool full)
{
    m_heldBack = SmartOfflineManager::isMetered();
    if (!m_heldBack)
        requestPass(full);
}

void OfflineFiles::shutdown()
{
    m_periodic.stop();
    m_localPass.stop();
    if (m_worker)
        m_worker->cancel();
    if (m_thread.isRunning()) {
        m_thread.quit();
        m_thread.wait(10'000);
    }
    m_worker = nullptr;
}

void OfflineFiles::setConnection(const net::ServerConnection &connection)
{
    m_connection = connection;
    if (m_worker)
        QMetaObject::invokeMethod(m_worker, [worker = m_worker, connection] { worker->setConnection(connection); });
}

void OfflineFiles::setKeepOriginals(bool value)
{
    if (m_keepOriginals == value)
        return;
    m_keepOriginals = value;
    QSettings().setValue(QLatin1StringView(keepOriginalsKey), value);
    Q_EMIT keepOriginalsChanged();
    if (!m_pinned.isEmpty())
        requestPass(false);
}

QString OfflineFiles::localFile(store::AccountStore &store, const QString &directory, FileId fileId,
                                const QString &etag, bool originalsOnly)
{
    try {
        const auto kept = Offline::file(store, fileId);
        if (!kept || kept->etag != etag || (originalsOnly && kept->localPath.endsWith(previewSuffix)))
            return {};
        const QString path = QDir(directory).filePath(kept->localPath);
        return QFileInfo::exists(path) ? path : QString();
    } catch (const store::SqlError &) {
        return {};
    }
}

QString OfflineFiles::albumPinId(const QString &albumId) const
{
    return Offline::albumPinId(albumId);
}

QString OfflineFiles::placePinId(const QString &place) const
{
    return Offline::placePinId(place);
}

void OfflineFiles::pinAlbum(const QString &albumId, const QString &title)
{
    try {
        Offline::pin(m_store, Offline::albumPinId(albumId), title);
    } catch (const store::SqlError &error) {
        Q_EMIT message(error.message());
        return;
    }
    m_pinned << Offline::albumPinId(albumId);
    Q_EMIT pinsChanged();
    requestPass(true);
}

void OfflineFiles::pinPlace(const QString &place)
{
    try {
        Offline::pin(m_store, Offline::placePinId(place), place);
    } catch (const store::SqlError &error) {
        Q_EMIT message(error.message());
        return;
    }
    m_pinned << Offline::placePinId(place);
    Q_EMIT pinsChanged();
    requestPass(true);
}

void OfflineFiles::pinSelection(const QVariantList &fileIds)
{
    QList<FileId> ids;
    for (const auto &value : fileIds)
        ids << value.toLongLong();
    if (ids.isEmpty())
        return;
    const QString id = u"selection:"_s + QUuid::createUuid().toString(QUuid::WithoutBraces);
    try {
        Offline::pin(m_store, id, tr("%n selected item(s)", nullptr, int(ids.size())), ids);
    } catch (const store::SqlError &error) {
        Q_EMIT message(error.message());
        return;
    }
    m_pinned << id;
    Q_EMIT pinsChanged();
    requestPass(false);
}

void OfflineFiles::unpin(const QString &pinId)
{
    try {
        Offline::unpin(m_store, pinId);
    } catch (const store::SqlError &error) {
        Q_EMIT message(error.message());
        return;
    }
    m_pinned.removeAll(pinId);
    Q_EMIT pinsChanged();
    // The pass removes what no other pin wants (when every pin's content is known).
    requestPass(false);
}

void OfflineFiles::albumRenamed(const QString &oldId, const QString &newId)
{
    const QString from = Offline::albumPinId(oldId);
    if (!m_pinned.contains(from))
        return;
    try {
        m_store.db().run(u"UPDATE offlinePin SET id = ?, title = ? WHERE id = ?"_s,
                         {Offline::albumPinId(newId), newId.section(u':', 1), from});
    } catch (const store::SqlError &error) {
        qCWarning(lcOffline) << error.message();
    }
}

QString OfflineFiles::displayFile(qint64 fileId)
{
    try {
        if (const auto item = m_store.anyItem(fileId))
            return localFile(m_store, m_directory, fileId, item->etag, false);
    } catch (const store::SqlError &) {
    }
    return {};
}

void OfflineFiles::removeAll()
{
    if (m_worker) {
        // On the worker's thread, after the pass that runs now (cancelled here): a pass running alongside would put
        // back a file it was downloading, or its row.
        m_worker->cancel();
        QMetaObject::invokeMethod(m_worker, &OfflineWorker::removeAll, Qt::QueuedConnection);
    } else {
        try {
            Offline::removeAll(m_store);
        } catch (const store::SqlError &error) {
            Q_EMIT message(error.message());
            return;
        }
        const QString directory = m_directory;
        (void)QtConcurrent::run([directory] { QDir(directory).removeRecursively(); });
        Q_EMIT message(tr("Offline files were removed."));
    }
    m_pinned.clear();
    m_files.clear();
    Q_EMIT pinsChanged();
    Q_EMIT filesChanged();
}

void OfflineFiles::refresh()
{
    requestPass(true);
}

void OfflineFiles::requestPass(bool full)
{
    if (!m_worker)
        return;
    if (m_running) {
        m_again = true;
        m_againFull = m_againFull || full;
        return;
    }
    if (m_pinned.isEmpty() && m_fileCount == 0)
        return;
    m_running = true;
    m_status = tr("Checking offline files…");
    Q_EMIT progressChanged();
    Q_EMIT passRequested(full, m_keepOriginals);
}

void OfflineFiles::onProgress(int done, int total, const QString &)
{
    m_status = tr("Downloading for offline use… %1 of %2").arg(done).arg(total);
    Q_EMIT progressChanged();
}

void OfflineFiles::onPassFinished(int downloaded, int failed, const QString &error)
{
    m_running = false;
    if (failed > 0)
        m_status = tr("%n item(s) could not be downloaded: %1", nullptr, failed).arg(error);
    else
        m_status = m_pinned.isEmpty() ? QString() : tr("Offline files are up to date.");
    Q_EMIT progressChanged();
    if (downloaded > 0)
        qCInfo(lcOffline) << "downloaded" << downloaded << "files";
    if (m_again) {
        const bool full = m_againFull;
        m_again = false;
        m_againFull = false;
        requestPass(full);
    }
}

void OfflineFiles::reloadState()
{
    if (m_reloading) {
        m_reload.start();
        return;
    }
    m_reloading = true;
    const QString path = m_databasePath;
    struct State
    {
        QStringList pinned;
        QVariantList pins;
        QSet<FileId> files;
        Offline::Totals totals;
    };
    auto future = QtConcurrent::run([path]() -> State {
        State state;
        try {
            store::AccountStore reader(path, store::Database::Mode::ReadOnly);
            for (const auto &pin : Offline::pins(reader)) {
                state.pinned << pin.id;
                state.pins.append(QVariantMap{{u"id"_s, pin.id},
                                              {u"title"_s, pin.title},
                                              {u"kind"_s, pin.kind()},
                                              {u"wanted"_s, pin.wanted},
                                              {u"kept"_s, pin.kept},
                                              {u"bytes"_s, double(pin.bytes)}});
            }
            state.files = Offline::fileIds(reader);
            state.totals = Offline::totals(reader);
        } catch (const store::SqlError &error) {
            qCWarning(lcOffline) << error.message();
        }
        return state;
    });
    future.then(this, [this](const State &state) {
        m_reloading = false;
        m_pinned = state.pinned;
        m_pins = state.pins;
        const bool filesChanged_ = m_files != state.files || m_totalBytes != state.totals.bytes;
        m_files = state.files;
        m_fileCount = state.totals.files;
        m_totalBytes = state.totals.bytes;
        Q_EMIT pinsChanged();
        if (filesChanged_)
            Q_EMIT filesChanged();
    });
}

} // namespace ncp::core

#include "OfflineFiles.moc"
