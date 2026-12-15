// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Session.h"
#include "SmartOfflineManager.h" // memory-perf

#include "SmartAlbumSync.h" // create-finish

#include "domain/LocalFileName.h"
#include "edit/EditLibrary.h"
#include "net/Login.h"
#include "net/PhotosApi.h"
#include "store/CacheImportanceStore.h" // d8-quality
#include "store/OfflineStore.h"
#include "store/Outbox.h"
#include "store/Sqlite.h"
#include <QTimer>

#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocale>
#include <QLoggingCategory>
#include <QSaveFile>
#include <QtConcurrent/QtConcurrentRun>
#include <QThreadStorage>

Q_LOGGING_CATEGORY(lcSession, "ncp.session")

using namespace Qt::StringLiterals;

namespace ncp::core {

using store::OutboxQueue::enqueue;
using store::PendingOperation;

// media-finish: the local copies a video's poster frame is read from (an offline original, the desktop client's copy),
// looked up on the pipeline's worker threads with a read-only connection per thread.
static media::ImagePipeline::LocalCopyResolver posterLocalCopies(const QString &databasePath, const QString &offlineDirectory,
                                                                 const store::DesktopClient::Copies &copies)
{
    return [databasePath, offlineDirectory, copies](FileId fileId, const QString &etag) -> QString {
        static QThreadStorage<QHash<QString, std::shared_ptr<store::AccountStore>>> readers;
        try {
            auto &map = readers.localData();
            auto reader = map.value(databasePath);
            if (!reader) {
                reader = std::make_shared<store::AccountStore>(databasePath, store::Database::Mode::ReadOnly);
                map.insert(databasePath, reader);
            }
            if (const QString offline = OfflineFiles::localFile(*reader, offlineDirectory, fileId, etag, true); !offline.isEmpty())
                return offline;
            const auto item = reader->anyItem(fileId);
            return item && item->etag == etag ? copies.localCopy(*item) : QString();
        } catch (const store::SqlError &) {
            return {};
        }
    };
}

Session::Session(Account account, QString appPassword, QString dataDirectory, QString cacheDirectory, QObject *parent)
    : QObject(parent)
    , m_account(std::move(account))
    , m_connection(QUrl(m_account.serverUrl), m_account.userId, m_account.loginName, std::move(appPassword))
    , m_dataDirectory(std::move(dataDirectory))
    , m_cacheDirectory(std::move(cacheDirectory))
{
    QDir().mkpath(m_dataDirectory);
    m_databasePath = m_dataDirectory + u"/library.sqlite"_s;
    m_store = std::make_unique<store::AccountStore>(m_databasePath);
    m_store->migrate();
    loadFeatures();
    m_pipeline = new media::ImagePipeline(m_cacheDirectory, m_connection, this);
    // testdata: local thumbnails (HEIC, RAW) of files the grids name by id only find their path in the index.
    m_pipeline->setPathResolver(media::ImagePipeline::pathsFromIndex(m_databasePath));
    m_pipeline->setImportanceProvider(media::ImagePipeline::importanceFromIndex(m_databasePath)); // d8-quality (Apple §18.2)
    connect(m_pipeline, &media::ImagePipeline::originalReady, this,
            [this](FileId id, const QString &path) { Q_EMIT originalReady(id, path); });
    connect(m_pipeline, &media::ImagePipeline::originalFailed, this,
            [this](FileId id, const QString &text) { Q_EMIT originalFailed(id, text); });
    connect(m_pipeline, &media::ImagePipeline::originalProgress, this, [this](FileId id, qint64 received, qint64 total) {
        Q_EMIT originalProgress(id, total > 0 ? double(received) / double(total) : 0);
    });
    // share-offline: offline files in the account's data folder (SPEC §7.19).
    m_offline = new OfflineFiles(*m_store, m_databasePath, m_dataDirectory + u"/Offline"_s, m_connection, this);
    connect(m_offline, &OfflineFiles::message, this, &Session::message);
    connect(m_offline, &OfflineFiles::unauthorized, this, &Session::unauthorized);
    m_pipeline->setLocalCopyResolver(posterLocalCopies(m_databasePath, m_offline->directory(), {})); // media-finish
    // Editing (D5): edit recipes; the pipeline delivers edited renditions through them.
    m_edits = new edit::EditLibrary(m_databasePath, m_connection, m_cacheDirectory, m_pipeline, this);
    connect(m_edits, &edit::EditLibrary::message, this, &Session::message);
    connect(m_edits, &edit::EditLibrary::filesChanged, this, [this] {
        QTimer::singleShot(1500, this, [this] { Q_EMIT syncRequested(int(store::SyncEngine::Reconcile::IfDue)); });
    });
    connect(this, &Session::syncChanged, m_edits, [this] {
        if (m_status.state == store::SyncStatus::State::Idle && m_status.lastSync > 0)
            m_edits->syncFinished();
    });
    // Counts in the sidebar follow the index, but not on every row written during a sync.
    m_summaryTimer.setSingleShot(true);
    m_summaryTimer.setInterval(800);
    connect(&m_summaryTimer, &QTimer::timeout, this, &Session::updateSummary);
    connect(&store::ChangeHub::instance(), &store::ChangeHub::tablesChanged, this,
            [this](const QString &path, const QSet<QString> &tables) {
                if (path == m_databasePath && tables.contains(u"media"_s) && !m_summaryTimer.isActive())
                    m_summaryTimer.start();
            });
    updateSummary();
}

Session::~Session()
{
    shutdown();
}

void Session::start()
{
    if (m_started)
        return;
    m_started = true;
    m_sync = new store::SyncEngine(m_databasePath, m_connection, m_features);
    m_sync->moveToThread(&m_syncThread);
    connect(&m_syncThread, &QThread::finished, m_sync, &QObject::deleteLater);
    connect(this, &Session::syncRequested, m_sync, &store::SyncEngine::sync);
    connect(this, &Session::albumsRefreshRequested, m_sync, &store::SyncEngine::refreshAlbums);
    connect(this, &Session::albumRefreshRequested, m_sync, &store::SyncEngine::refreshAlbumContent);
    connect(this, &Session::placesRefreshRequested, m_sync, &store::SyncEngine::refreshPlaces);
    connect(this, &Session::placeRefreshRequested, m_sync, &store::SyncEngine::refreshPlaceContent);
    connect(this, &Session::featuresUpdated, m_sync, &store::SyncEngine::updateFeatures);
    connect(m_sync, &store::SyncEngine::statusChanged, this, &Session::onStatus);
    connect(m_sync, &store::SyncEngine::unauthorized, this, &Session::unauthorized);
    connect(m_sync, &store::SyncEngine::collectionError, this, &Session::message);
    m_syncThread.setObjectName(u"Sync"_s);
    m_syncThread.start();

    m_outbox = new store::Outbox(m_databasePath, m_connection);
    m_outbox->moveToThread(&m_outboxThread);
    connect(&m_outboxThread, &QThread::finished, m_outbox, &QObject::deleteLater);
    connect(this, &Session::outboxRunRequested, m_outbox, &store::Outbox::run);
    connect(m_outbox, &store::Outbox::stateChanged, this, [this](int pending, int failed, const QString &error) {
        m_pending = pending;
        m_failed = failed;
        m_outboxError = error;
        Q_EMIT outboxChanged();
    });
    connect(m_outbox, &store::Outbox::unauthorized, this, &Session::unauthorized);
    connect(m_outbox, &store::Outbox::albumChanged, this, [this](const QString &id) { refreshAlbum(id, true); });
    connect(m_outbox, &store::Outbox::albumsChanged, this, [this] { refreshAlbums(true); });
    connect(m_outbox, &store::Outbox::userConfigRefused, this, &Session::detectFeatures);
    connect(m_outbox, &store::Outbox::userConfigRetried, this, &Session::detectFeatures);
    connect(m_outbox, &store::Outbox::filesChanged, this, [this] {
        // Give the server a moment, then pick up what changed.
        QTimer::singleShot(1500, this, [this] { Q_EMIT syncRequested(int(store::SyncEngine::Reconcile::IfDue)); });
    });
    m_outboxThread.setObjectName(u"Outbox"_s);
    m_outboxThread.start();

    // Every 5 minutes while running (SPEC §5.4).
    m_periodicSync.setInterval(5 * 60 * 1000);
    connect(&m_periodicSync, &QTimer::timeout, this, [this] { Q_EMIT syncRequested(int(store::SyncEngine::Reconcile::IfDue)); });
    m_periodicSync.start();

    Q_EMIT syncRequested(int(store::SyncEngine::Reconcile::Opened));
    Q_EMIT outboxRunRequested();
    detectFeatures();

    // share-offline: offline downloads, and the desktop client's sync folders of this account (read off the GUI thread).
    m_offline->start();
    const QString server = m_account.serverUrl;
    const QString user = m_account.userId;
    QtConcurrent::run([server, user] { return store::DesktopClient::Copies::forAccount(server, user); })
        .then(this, [this](const store::DesktopClient::Copies &copies) {
            m_desktopCopies = copies;
            m_pipeline->setLocalCopyResolver(posterLocalCopies(m_databasePath, m_offline->directory(), copies)); // media-finish
            Q_EMIT desktopClientChanged();
        });
    m_edits->start(); // Editing (D5)
    // create-finish: smart albums shared with the user's other devices (Apple §16.4).
    SmartAlbumSync::of(this);
    // memory-perf: smart offline (SPEC §7.19, Apple §15.8.1): passes after syncs, kept previews for the pipeline.
    SmartOfflineManager::of(this);
}

void Session::shutdown()
{
    if (m_offline)
        m_offline->shutdown();
    if (m_sync)
        m_sync->cancel();
    if (m_outbox)
        m_outbox->cancel();
    m_periodicSync.stop();
    for (QThread *thread : {&m_syncThread, &m_outboxThread}) {
        if (thread->isRunning()) {
            thread->quit();
            thread->wait(10'000);
        }
    }
    m_sync = nullptr;
    m_outbox = nullptr;
    if (m_edits) // Editing (D5)
        m_edits->shutdown();
}

QObject *Session::editsObject() const
{
    return m_edits;
}

QString Session::initials() const
{
    const auto parts = displayName().split(u' ', Qt::SkipEmptyParts);
    QString result;
    for (const auto &part : parts) {
        result += part.front().toUpper();
        if (result.size() == 2)
            break;
    }
    return result.isEmpty() ? u"?"_s : result;
}

QString Session::syncText() const
{
    using S = store::SyncStatus::State;
    switch (m_status.state) {
    case S::InitialSync:
        return tr("Loading your library… %L1 items").arg(m_status.itemsFetched);
    case S::Syncing:
        return tr("Updating…");
    case S::Reconciling:
        return tr("Checking library… %L1 items").arg(m_status.itemsFetched);
    case S::Offline:
        return tr("Offline");
    case S::Failed:
        return tr("Couldn't update: %1").arg(m_status.message);
    case S::Unauthorized:
        return tr("Signed out");
    case S::Idle:
        break;
    }
    if (m_status.lastSync <= 0)
        return {};
    const qint64 ago = QDateTime::currentSecsSinceEpoch() - qint64(m_status.lastSync);
    if (ago < 90)
        return tr("Updated just now");
    if (ago < 3600)
        return tr("Updated %n minute(s) ago", nullptr, int(ago / 60));
    return tr("Updated %1").arg(QLocale().toString(QDateTime::fromSecsSinceEpoch(qint64(m_status.lastSync)), QLocale::ShortFormat));
}

void Session::onStatus(const store::SyncStatus &status)
{
    m_status = status;
    Q_EMIT syncChanged();
    if (status.state == store::SyncStatus::State::Idle)
        updateSummary();
}

QVariantMap Session::featuresMap() const
{
    QVariantMap map;
    for (int f = 0; f < int(ServerFeature::Count_); ++f)
        map.insert(featureName(ServerFeature(f)), m_features.has(ServerFeature(f)));
    map.insert(u"serverVersion"_s, m_features.serverVersion.toString());
    map.insert(u"photosAppVersion"_s, m_features.photosAppVersion);
    map.insert(u"extended"_s, m_features.hasExtendedFeatures());
    map.insert(u"sourceFolders"_s, m_features.userConfig.photosSourceFolders);
    map.insert(u"uploadFolder"_s, m_features.userConfig.photosLocation);
    return map;
}

QVariantMap Session::summary() const
{
    return m_summary;
}

void Session::updateSummary()
{
    try {
        const auto s = m_store->summary();
        m_summary = {{u"photos"_s, s.photos}, {u"videos"_s, s.videos}, {u"favorites"_s, s.favorites}};
        Q_EMIT summaryChanged();
    } catch (const store::SqlError &error) {
        qCWarning(lcSession) << error.message();
    }
}

void Session::loadFeatures()
{
    QFile file(m_dataDirectory + u"/features.json"_s);
    if (file.open(QIODevice::ReadOnly))
        m_features = ServerFeatures::fromJson(QJsonDocument::fromJson(file.readAll()).object());
}

void Session::saveFeatures()
{
    QSaveFile file(m_dataDirectory + u"/features.json"_s);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(m_features.toJson()).toJson());
        file.commit();
    }
}

QString Session::userConfigValue(const QString &key, const QStringList &folders)
{
    // As the server validates (photos-server-api.md §2.2): absolute, no "..".
    QJsonArray clean;
    for (QString folder : folders) {
        folder = folder.trimmed();
        while (folder.size() > 1 && folder.endsWith(u'/'))
            folder.chop(1);
        if (!folder.startsWith(u'/') || folder.split(u'/').contains(u".."_s))
            return {};
        if (!clean.contains(folder))
            clean.append(folder);
    }
    if (clean.isEmpty())
        return {};
    if (key == u"photosLocation")
        return clean.size() == 1 ? clean.first().toString() : QString();
    return QString::fromUtf8(QJsonDocument(clean).toJson(QJsonDocument::Compact));
}

bool Session::setTimelineFolders(const QStringList &folders)
{
    const QString value = userConfigValue(u"photosSourceFolders"_s, folders);
    if (value.isEmpty())
        return false;
    writeUserConfig(u"photosSourceFolders"_s, value);
    // The sync engine sees other folders and builds the index again.
    Q_EMIT syncRequested(int(store::SyncEngine::Reconcile::IfDue));
    return true;
}

bool Session::setUploadFolder(const QString &folder)
{
    const QString value = userConfigValue(u"photosLocation"_s, {folder});
    if (value.isEmpty())
        return false;
    writeUserConfig(u"photosLocation"_s, value);
    return true;
}

void Session::writeUserConfig(const QString &key, const QString &value)
{
    if (m_features.userConfig.rawValue(key) == value)
        return;
    PendingOperation op;
    op.kind = PendingOperation::Kind::UserConfig;
    op.payload[u"key"_s] = key;
    op.payload[u"value"_s] = value;
    try {
        enqueue(*m_store, op);
    } catch (const store::SqlError &error) {
        Q_EMIT message(error.message());
        return;
    }
    m_features.userConfig.apply(key, value);
    saveFeatures();
    Q_EMIT featuresUpdated(m_features);
    Q_EMIT featuresChanged();
    Q_EMIT outboxRunRequested();
}

void Session::applyPendingUserConfig(PhotosUserConfig &config)
{
    try {
        auto statement =
            m_store->db().prepare(u"SELECT json_extract(payload, '$.key'), json_extract(payload, '$.value') "
                                  u"FROM operation WHERE kind = 'userConfig' AND state = 'pending' ORDER BY id"_s);
        while (statement.step())
            config.apply(statement.text(0), statement.text(1));
    } catch (const store::SqlError &error) {
        qCWarning(lcSession) << "pending config:" << error.message();
    }
}

void Session::detectFeatures()
{
    if (m_detecting)
        return;
    m_detecting = true;
    const auto connection = m_connection;
    const auto cached = m_features.detectedAt > 0 ? std::optional(m_features) : std::nullopt;
    auto future = QtConcurrent::run([connection, cached]() -> std::pair<std::optional<ServerFeatures>, QString> {
        try {
            return {net::FeatureDetector::detect(connection, cached), {}};
        } catch (const net::NetworkError &error) {
            if (error.kind() == net::NetworkError::Kind::Unauthorized)
                return {std::nullopt, u"unauthorized"_s};
            if (cached) {
                if (auto fallback = net::FeatureDetector::fallback(error, *cached))
                    return {fallback, {}};
            }
            return {std::nullopt, error.description()};
        }
    });
    future.then(this, [this](const std::pair<std::optional<ServerFeatures>, QString> &result) {
        m_detecting = false;
        if (result.second == u"unauthorized") {
            Q_EMIT unauthorized();
            return;
        }
        if (!result.first)
            return;
        ServerFeatures detected = *result.first;
        applyPendingUserConfig(detected.userConfig);
        const bool foldersChanged =
            detected.userConfig.photosSourceFolders != m_features.userConfig.photosSourceFolders;
        const bool first = m_features.detectedAt <= 0;
        m_features = detected;
        saveFeatures();
        Q_EMIT featuresUpdated(m_features);
        Q_EMIT featuresChanged();
        if (first || foldersChanged)
            Q_EMIT syncRequested(int(store::SyncEngine::Reconcile::IfDue));
    });
}

void Session::syncNow()
{
    Q_EMIT syncRequested(int(store::SyncEngine::Reconcile::Now));
    Q_EMIT outboxRunRequested();
    refreshAlbums(true);
    m_offline->refresh();
}

void Session::refresh()
{
    Q_EMIT syncRequested(int(store::SyncEngine::Reconcile::Refresh));
    Q_EMIT outboxRunRequested();
}

void Session::retryFailedOperations()
{
    if (m_outbox)
        QMetaObject::invokeMethod(m_outbox, &store::Outbox::retryFailed);
}

void Session::discardFailedOperations()
{
    if (m_outbox)
        QMetaObject::invokeMethod(m_outbox, &store::Outbox::discardFailed);
}

QList<FileId> Session::ids(const QVariantList &list) const
{
    QList<FileId> result;
    for (const auto &value : list)
        result.append(value.toLongLong());
    return result;
}

static QVariantMap itemMap(const MediaItem &item)
{
    QVariantMap map{
        {u"fileId"_s, item.fileId},
        {u"path"_s, item.path},
        {u"name"_s, item.name},
        {u"mimeType"_s, item.mimeType},
        {u"isVideo"_s, item.kind == MediaKind::Video},
        {u"size"_s, item.size},
        {u"etag"_s, item.etag},
        {u"timestamp"_s, item.timestamp()},
        {u"date"_s, QDateTime::fromSecsSinceEpoch(qint64(item.timestamp()))},
        {u"isFavorite"_s, item.isFavorite},
        {u"place"_s, item.place},
        {u"placeCountry"_s, item.placeCountry},
        {u"caption"_s, item.caption},
        {u"isLivePhoto"_s, item.isLivePhoto()},
        {u"livePhotoPeer"_s, item.livePhotoPeer.value_or(0)},
        {u"hasPreview"_s, item.hasPreview},
        {u"isArchived"_s, item.isArchived},
        {u"canDelete"_s, item.permissions.canDelete()},
        {u"canWrite"_s, item.permissions.canWrite()},
        {u"isOwn"_s, item.isOwnStorage()},
        {u"ownerId"_s, item.ownerId},
        {u"ownerDisplayName"_s, item.ownerDisplayName},
        {u"blurhash"_s, item.blurhash},
        {u"directory"_s, item.directory()},
    };
    if (item.width)
        map.insert(u"width"_s, *item.width);
    if (item.height)
        map.insert(u"height"_s, *item.height);
    if (item.hasLocation()) {
        map.insert(u"latitude"_s, *item.latitude);
        map.insert(u"longitude"_s, *item.longitude);
    }
    if (item.duration)
        map.insert(u"duration"_s, *item.duration);
    if (item.capturedAt)
        map.insert(u"capturedAt"_s, *item.capturedAt);
    if (item.captureOffset) // viewer: the info panel names the capture's zone when it is not the computer's
        map.insert(u"captureOffset"_s, *item.captureOffset);
    return map;
}

QVariantMap Session::item(qint64 fileId)
{
    try {
        if (const auto found = m_store->anyItem(fileId))
            return itemMap(*found);
    } catch (const store::SqlError &error) {
        qCWarning(lcSession) << error.message();
    }
    return {};
}

void Session::setFavorite(const QVariantList &fileIds, bool favorite)
{
    try {
        for (const auto &found : m_store->items(ids(fileIds))) {
            if (found.isFavorite == favorite)
                continue;
            PendingOperation op;
            op.kind = PendingOperation::Kind::Favorite;
            op.fileId = found.fileId;
            op.path = found.path;
            op.payload[u"favorite"_s] = favorite;
            enqueue(*m_store, op);
        }
    } catch (const store::SqlError &error) {
        Q_EMIT message(error.message());
    }
    Q_EMIT outboxRunRequested();
}

void Session::toggleFavorite(qint64 fileId)
{
    try {
        if (const auto found = m_store->item(fileId))
            setFavorite({fileId}, !found->isFavorite);
    } catch (const store::SqlError &error) {
        reportDatabaseError(error);
    }
}

void Session::reportDatabaseError(const store::SqlError &error)
{
    // A full disk, an I/O error or a database another connection kept locked for longer than the busy timeout: the
    // change was not stored (writes are one transaction, so nothing is half done) and the user is told.
    qCWarning(lcSession) << "database error:" << error.message();
    Q_EMIT message(tr("The change could not be saved: %1").arg(error.message()));
}

void Session::deleteItems(const QVariantList &fileIds)
{
    try {
        for (const auto &found : m_store->items(ids(fileIds))) {
            if (!found.isOwnStorage() && !found.permissions.canDelete())
                continue;
            PendingOperation op;
            op.kind = PendingOperation::Kind::Delete;
            op.fileId = found.fileId;
            op.path = found.path;
            op.etag = found.etag;
            enqueue(*m_store, op);
        }
    } catch (const store::SqlError &error) {
        Q_EMIT message(error.message());
    }
    Q_EMIT outboxRunRequested();
}

void Session::archiveItems(const QVariantList &fileIds, bool archive)
{
    try {
        for (const auto &found : m_store->items(ids(fileIds))) {
            if (!found.isOwnStorage())
                continue;
            QString destination;
            if (archive) {
                if (found.isArchived)
                    continue;
                destination = u"/.archive"_s + found.path;
            } else {
                if (!found.isArchived)
                    continue;
                destination = found.path.mid(9); // drop "/.archive"
            }
            PendingOperation op;
            op.kind = PendingOperation::Kind::Move;
            op.fileId = found.fileId;
            op.path = found.path;
            op.etag = found.etag;
            op.payload[u"destination"_s] = destination;
            enqueue(*m_store, op);
        }
    } catch (const store::SqlError &error) {
        Q_EMIT message(error.message());
    }
    Q_EMIT outboxRunRequested();
}

void Session::noteViewed(qint64 fileId)
{
    // d8-quality: a photo counts as viewed once it was shown for a second (Apple §18.2.1); flicking past records
    // nothing. Under memory pressure its decodes stay.
    m_pipeline->setViewerFocus(fileId);
    m_viewing = fileId;
    QTimer::singleShot(1000, this, [this, fileId] {
        if (m_viewing != fileId)
            return;
        try {
            m_store->noteViewed(fileId);
        } catch (const store::SqlError &) {
        }
    });
    m_edits->noteViewed(fileId); // Editing (D5): pick up recipes made elsewhere
}

// d8-quality: an album opened counts for its photos' importance for 30 days (Apple §18.2.2).
void Session::noteAlbumOpened(const QString &albumId)
{
    try {
        store::CacheImportanceStore(m_store->db()).noteAlbumOpened(albumId);
    } catch (const store::SqlError &) {
    }
}

QString Session::webUrl(qint64 fileId) const
{
    return m_connection.url(u"index.php/f/"_s + QString::number(fileId)).toString();
}

void Session::openInBrowser(qint64 fileId) const
{
    QDesktopServices::openUrl(QUrl(webUrl(fileId)));
}

void Session::exportItems(const QVariantList &fileIds, const QString &folderOrUrl)
{
    const QString folder = folderOrUrl.startsWith(u"file:"_s) ? QUrl(folderOrUrl).toLocalFile() : folderOrUrl;
    std::vector<MediaItem> items;
    try {
        for (const auto id : ids(fileIds)) {
            if (auto found = m_store->anyItem(id))
                items.push_back(*found);
        }
    } catch (const store::SqlError &error) {
        qCWarning(lcSession) << "database error:" << error.message();
        Q_EMIT exportFinished(0, folder, error.message());
        return;
    }
    const auto connection = m_connection;
    const QString cache = m_cacheDirectory;
    const QString databasePath = m_databasePath;
    const QString offlineDirectory = m_offline->directory();
    const auto desktopCopies = m_desktopCopies;
    auto future = QtConcurrent::run([items, connection, folder, cache, databasePath, offlineDirectory,
                                     desktopCopies]() -> std::pair<int, QString> {
        int count = 0;
        const net::DavClient dav(connection);
        // share-offline: kept offline originals and the desktop client's copies first.
        std::unique_ptr<store::AccountStore> reader;
        try {
            reader = std::make_unique<store::AccountStore>(databasePath, store::Database::Mode::ReadOnly);
        } catch (const store::SqlError &) {
        }
        for (const auto &item : items) {
            // The name comes from the server: one plain file name inside the chosen folder, never a path out of it.
            const QString target =
                domain::LocalFileName::uniquePath(folder, domain::LocalFileName::sanitized(item.name, item.fileId));
            if (!domain::LocalFileName::isInside(folder, target))
                continue;
            QString cached = reader ? OfflineFiles::localFile(*reader, offlineDirectory, item.fileId, item.etag, true)
                                    : QString();
            if (cached.isEmpty())
                cached = desktopCopies.localCopy(item);
            if (cached.isEmpty())
                cached = media::CachePaths::original(cache, item.fileId, item.etag, item.name);
            try {
                if (QFileInfo::exists(cached))
                    QFile::copy(cached, target);
                else
                    dav.download(connection.originalUrl(item.path), target);
                // Keep the capture time as the file's modification time.
                QFile file(target);
                if (file.open(QIODevice::ReadWrite))
                    file.setFileTime(QDateTime::fromSecsSinceEpoch(qint64(item.timestamp())), QFileDevice::FileModificationTime);
                ++count;
            } catch (const net::NetworkError &error) {
                return {count, error.description()};
            }
        }
        return {count, {}};
    });
    future.then(this, [this, folder](const std::pair<int, QString> &result) {
        Q_EMIT exportFinished(result.first, folder, result.second);
    });
}

void Session::requestOriginal(qint64 fileId)
{
    // share-offline: a local copy needs no download.
    if (const QString local = localCopy(fileId); !local.isEmpty()) {
        QTimer::singleShot(0, this, [this, fileId, local] { Q_EMIT originalReady(fileId, local); });
        return;
    }
    try {
        if (const auto found = m_store->anyItem(fileId))
            m_pipeline->fetchOriginal(*found);
    } catch (const store::SqlError &error) {
        qCWarning(lcSession) << "database error:" << error.message();
        Q_EMIT originalFailed(fileId, error.message());
    }
}

QString Session::cachedOriginal(qint64 fileId)
{
    if (const QString local = localCopy(fileId); !local.isEmpty())
        return local;
    try {
        if (const auto found = m_store->anyItem(fileId))
            return m_pipeline->cachedOriginal(found->fileId, found->etag);
    } catch (const store::SqlError &error) {
        qCWarning(lcSession) << "database error:" << error.message();
    }
    return {};
}

void Session::clearCache()
{
    m_pipeline->clearDiskCache();
    Q_EMIT message(tr("The cache was cleared."));
}

void Session::refreshAlbums(bool force)
{
    Q_EMIT albumsRefreshRequested(force);
}

void Session::refreshAlbum(const QString &albumId, bool force)
{
    Q_EMIT albumRefreshRequested(albumId, force);
}

void Session::refreshPlaces(bool force)
{
    Q_EMIT placesRefreshRequested(force);
}

void Session::refreshPlace(const QString &place)
{
    Q_EMIT placeRefreshRequested(place);
}

QVariantMap Session::album(const QString &albumId)
{
    std::optional<Album> found;
    try {
        found = m_store->album(albumId);
    } catch (const store::SqlError &error) {
        qCWarning(lcSession) << "database error:" << error.message();
    }
    if (!found)
        return {};
    QVariantList collaborators;
    for (const auto &c : found->collaborators)
        collaborators.append(QVariantMap{{u"id"_s, c.id}, {u"label"_s, c.label}, {u"type"_s, int(c.type)}});
    return {{u"id"_s, found->id()},
            {u"name"_s, found->name},
            {u"title"_s, found->title},
            {u"kind"_s, toString(found->kind)},
            {u"isShared"_s, found->kind == AlbumKind::Shared},
            {u"ownerDisplayName"_s, found->ownerDisplayName},
            {u"location"_s, found->location},
            {u"description"_s, found->description},
            {u"itemCount"_s, found->itemCount},
            {u"cover"_s, qint64(found->displayCover().value_or(0))},
            {u"dateStart"_s, found->dateStart.value_or(0)},
            {u"dateEnd"_s, found->dateEnd.value_or(0)},
            {u"collaborators"_s, collaborators}};
}

QString Session::createAlbum(const QString &name)
{
    const QString clean = name.trimmed().replace(u'/', u'-');
    if (clean.isEmpty())
        return {};
    PendingOperation op;
    op.kind = PendingOperation::Kind::AlbumCreate;
    op.payload[u"name"_s] = clean;
    try {
        enqueue(*m_store, op);
    } catch (const store::SqlError &error) {
        // No id for an album that was not created (callers would add photos to it).
        reportDatabaseError(error);
        return {};
    }
    Q_EMIT outboxRunRequested();
    return u"own:"_s + clean;
}

void Session::renameAlbum(const QString &albumId, const QString &newName)
{
    const QString clean = newName.trimmed().replace(u'/', u'-');
    if (clean.isEmpty())
        return;
    PendingOperation op;
    op.kind = PendingOperation::Kind::AlbumRename;
    op.payload[u"albumId"_s] = albumId;
    op.payload[u"newName"_s] = clean;
    try {
        enqueue(*m_store, op);
    } catch (const store::SqlError &error) {
        reportDatabaseError(error);
        return;
    }
    m_offline->albumRenamed(albumId, u"own:"_s + clean);
    Q_EMIT outboxRunRequested();
}

void Session::deleteAlbum(const QString &albumId)
{
    PendingOperation op;
    op.kind = PendingOperation::Kind::AlbumDelete;
    op.payload[u"albumId"_s] = albumId;
    try {
        enqueue(*m_store, op);
    } catch (const store::SqlError &error) {
        reportDatabaseError(error);
        return;
    }
    Q_EMIT outboxRunRequested();
}

void Session::addToAlbum(const QString &albumId, const QVariantList &fileIds)
{
    // What was queued before a database error stays queued (each operation is one transaction) and is sent.
    try {
        for (const auto &found : m_store->items(ids(fileIds))) {
            // Only own files can be added (the server copies from the user's files).
            if (!found.isOwnStorage())
                continue;
            PendingOperation op;
            op.kind = PendingOperation::Kind::AlbumAdd;
            op.fileId = found.fileId;
            op.path = found.path;
            op.payload[u"albumId"_s] = albumId;
            op.payload[u"userPath"_s] = found.path;
            enqueue(*m_store, op);
        }
    } catch (const store::SqlError &error) {
        reportDatabaseError(error);
    }
    Q_EMIT outboxRunRequested();
}

void Session::removeFromAlbum(const QString &albumId, const QVariantList &fileIds)
{
    try {
        for (const auto id : ids(fileIds)) {
            const QString child = m_store->albumChildName(albumId, id);
            if (child.isEmpty())
                continue;
            PendingOperation op;
            op.kind = PendingOperation::Kind::AlbumRemove;
            op.fileId = id;
            op.payload[u"albumId"_s] = albumId;
            op.payload[u"childName"_s] = child;
            enqueue(*m_store, op);
        }
    } catch (const store::SqlError &error) {
        reportDatabaseError(error);
    }
    Q_EMIT outboxRunRequested();
}

void Session::setAlbumCover(const QString &albumId, qint64 fileId)
{
    PendingOperation op;
    op.kind = PendingOperation::Kind::AlbumUpdate;
    op.payload[u"albumId"_s] = albumId;
    op.payload[u"cover"_s] = fileId;
    try {
        enqueue(*m_store, op);
    } catch (const store::SqlError &error) {
        reportDatabaseError(error);
        return;
    }
    Q_EMIT outboxRunRequested();
}

QVariantList Session::recentAlbums(int count)
{
    QVariantList result;
    try {
        for (const auto &a : m_store->albums(AlbumKind::Own)) {
            if (result.size() >= count)
                break;
            result.append(QVariantMap{{u"id"_s, a.id()}, {u"title"_s, a.title}});
        }
    } catch (const store::SqlError &error) {
        qCWarning(lcSession) << "database error:" << error.message();
    }
    return result;
}

// MARK: - share-offline

QStringList Session::desktopClientFolders() const
{
    QStringList folders;
    for (const auto &folder : m_desktopCopies.folders())
        folders << QDir::toNativeSeparators(folder.localPath);
    return folders;
}

QString Session::localCopy(qint64 fileId)
{
    try {
        const auto found = m_store->anyItem(fileId);
        if (!found)
            return {};
        const QString offline = OfflineFiles::localFile(*m_store, m_offline->directory(), fileId, found->etag, true);
        if (!offline.isEmpty())
            return offline;
        return m_desktopCopies.localCopy(*found);
    } catch (const store::SqlError &error) {
        qCWarning(lcSession) << error.message();
        return {};
    }
}

void Session::setAlbumCollaborators(const QString &albumId, const QVariantList &collaborators)
{
    std::optional<Album> album;
    try {
        album = m_store->album(albumId);
    } catch (const store::SqlError &error) {
        reportDatabaseError(error);
        return;
    }
    if (!album || album->kind != AlbumKind::Own)
        return;
    QList<Collaborator> desired;
    for (const auto &value : collaborators) {
        const auto map = value.toMap();
        desired.append({map.value(u"id"_s).toString(), map.value(u"label"_s).toString(),
                        Collaborator::Kind(map.value(u"type"_s).toInt())});
    }
    PendingOperation op;
    op.kind = PendingOperation::Kind::AlbumCollaborators;
    op.payload[u"albumId"_s] = albumId;
    op.payload[u"base"_s] = store::collaboratorsToJson(album->collaborators);
    op.payload[u"desired"_s] = store::collaboratorsToJson(desired);
    try {
        enqueue(*m_store, op);
    } catch (const store::SqlError &error) {
        Q_EMIT message(error.message());
        return;
    }
    Q_EMIT outboxRunRequested();
}

void Session::markSignedOut()
{
    m_account.signedOut = true;
    Q_EMIT accountChanged();
}

} // namespace ncp::core
