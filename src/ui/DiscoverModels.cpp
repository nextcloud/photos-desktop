// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "DiscoverModels.h"

#include "Models.h"
#include "core/Policy.h"
#include "net/Client.h"
#include "net/Http.h"
#include "net/LabelsApi.h"
#include "store/Sqlite.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QSettings>
#include <QStandardPaths>
#include <QUrl>
#include <QtConcurrent/QtConcurrentRun>

#include <cmath>

Q_LOGGING_CATEGORY(lcDiscoverUi, "ncp.ui.discover")

using namespace Qt::StringLiterals;

namespace ncp::ui {

namespace {

/// Re-reads a list model when one of `tables` changed in the session's database.
template<typename Model>
void observe(Model *model, QTimer &debounce, std::initializer_list<const char16_t *> tables)
{
    QSet<QString> names;
    for (const auto *table : tables)
        names.insert(QString::fromUtf16(table));
    debounce.setSingleShot(true);
    QObject::connect(&store::ChangeHub::instance(), &store::ChangeHub::tablesChanged, model,
                     [model, &debounce, names](const QString &path, const QSet<QString> &changed) {
                         if (model->session() && path == model->session()->databasePath() && changed.intersects(names))
                             debounce.start(250);
                     });
}

QString etagOf(store::AccountStore &store, const std::optional<FileId> &fileId)
{
    if (!fileId)
        return {};
    if (const auto item = store.anyItem(*fileId))
        return item->etag;
    return {};
}

} // namespace

// MARK: - MapClusterModel

MapClusterModel::MapClusterModel(QObject *parent)
    : QAbstractListModel(parent)
{
    // The index changes in bursts while syncing: re-read at most every 2 seconds.
    m_reloadTimer.setSingleShot(true);
    m_reloadTimer.setInterval(2000);
    connect(&m_reloadTimer, &QTimer::timeout, this, &MapClusterModel::reload);
    connect(&store::ChangeHub::instance(), &store::ChangeHub::tablesChanged, this,
            [this](const QString &path, const QSet<QString> &tables) {
                if (m_session && path == m_session->databasePath() && tables.contains(u"media"_s) &&
                    !m_reloadTimer.isActive())
                    m_reloadTimer.start();
            });
}

void MapClusterModel::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    m_session = session;
    Q_EMIT sessionChanged();
    reload();
}

QVariantList MapClusterModel::bounds() const
{
    if (!m_clusterer || m_clusterer->size() == 0)
        return {};
    const auto b = m_clusterer->bounds();
    return {b.minLatitude, b.minLongitude, b.maxLatitude, b.maxLongitude};
}

void MapClusterModel::reload()
{
    if (!m_session) {
        beginResetModel();
        m_rows.clear();
        m_clusterer.reset();
        endResetModel();
        Q_EMIT countChanged();
        Q_EMIT pointsChanged();
        return;
    }
    if (m_loading) {
        m_loadAgain = true;
        return;
    }
    m_loading = true;
    struct Loaded
    {
        std::shared_ptr<const domain::MapClusterer> clusterer;
        QStringList etags, mimeTypes;
    };
    const QString path = m_session->databasePath();
    auto future = QtConcurrent::run([path]() -> Loaded {
        try {
            store::AccountStore db(path, store::Database::Mode::ReadOnly);
            auto points = store::DiscoverStore(db).mapPoints();
            // The store keeps only valid coordinates, as the clusterer does, so the lists stay parallel.
            Loaded loaded;
            loaded.etags = std::move(points.etags);
            loaded.mimeTypes = std::move(points.mimeTypes);
            loaded.clusterer = std::make_shared<const domain::MapClusterer>(std::move(points.points));
            return loaded;
        } catch (const store::SqlError &error) {
            qCWarning(lcDiscoverUi) << "map points:" << error.message();
            return {};
        }
    });
    future.then(this, [this](const Loaded &loaded) {
        m_loading = false;
        if (loaded.clusterer && loaded.clusterer->size() == loaded.etags.size()) {
            m_clusterer = loaded.clusterer;
            m_etags = loaded.etags;
            m_mimeTypes = loaded.mimeTypes;
        }
        m_loaded = true;
        m_level = -1; // rebuild every marker: covers may have changed
        Q_EMIT pointsChanged();
        recluster();
        if (m_loadAgain) {
            m_loadAgain = false;
            m_reloadTimer.start();
        }
    });
}

void MapClusterModel::setViewport(double minLatitude, double minLongitude, double maxLatitude, double maxLongitude,
                                  double zoom)
{
    const domain::GeoRegion region{minLatitude, minLongitude, maxLatitude, maxLongitude};
    if (m_hasViewport && region == m_viewport && zoom == m_zoom)
        return;
    m_viewport = region;
    m_zoom = zoom;
    m_hasViewport = true;
    recluster();
}

void MapClusterModel::recluster()
{
    if (!m_clusterer || !m_hasViewport) {
        if (!m_rows.empty()) {
            beginResetModel();
            m_rows.clear();
            endResetModel();
            Q_EMIT countChanged();
        }
        return;
    }
    QElapsedTimer timer;
    timer.start();
    const auto clusters = m_clusterer->clusters(m_zoom, m_viewport, 96, 62); // markers are 58 px with their badge's overlap
    const int level = int(std::floor(std::max(0.0, m_zoom)));
    std::vector<Row> rows;
    rows.reserve(clusters.size());
    for (const auto &cluster : clusters) {
        Row row;
        row.key = cluster.cell;
        row.cluster = cluster;
        const auto &cover = m_clusterer->points()[size_t(cluster.cover)];
        row.coverId = cover.fileId;
        row.coverLatitude = cover.latitude;
        row.coverLongitude = cover.longitude;
        row.coverSource = previewUrl(cover.fileId, m_etags.value(cluster.cover), 256, m_mimeTypes.value(cluster.cover));
        rows.push_back(std::move(row));
    }
    m_lastClusterMs = double(timer.nsecsElapsed()) / 1e6;

    if (level != m_level) {
        // Another zoom level: other cells, all markers anew.
        m_level = level;
        beginResetModel();
        m_rows = std::move(rows);
        endResetModel();
        Q_EMIT countChanged();
        return;
    }
    // The same level: keep the markers of cells that stay (no flicker while panning), update them, add the new ones.
    QHash<qint64, size_t> incoming;
    for (size_t i = 0; i < rows.size(); ++i)
        incoming.insert(rows[i].key, i);
    for (int i = int(m_rows.size()) - 1; i >= 0; --i) {
        if (!incoming.contains(m_rows[size_t(i)].key)) {
            beginRemoveRows({}, i, i);
            m_rows.erase(m_rows.begin() + i);
            endRemoveRows();
        }
    }
    QSet<qint64> kept;
    for (int i = 0; i < int(m_rows.size()); ++i) {
        auto &row = m_rows[size_t(i)];
        const auto &fresh = rows[incoming.value(row.key)];
        kept.insert(row.key);
        if (fresh.cluster.count != row.cluster.count || fresh.coverSource != row.coverSource ||
            fresh.cluster.latitude != row.cluster.latitude || fresh.cluster.longitude != row.cluster.longitude ||
            !(fresh.cluster.bounds == row.cluster.bounds)) {
            row = fresh;
            Q_EMIT dataChanged(index(i), index(i));
        }
    }
    std::vector<Row> added;
    for (auto &row : rows) {
        if (!kept.contains(row.key))
            added.push_back(std::move(row));
    }
    if (!added.empty()) {
        beginInsertRows({}, int(m_rows.size()), int(m_rows.size() + added.size()) - 1);
        for (auto &row : added)
            m_rows.push_back(std::move(row));
        endInsertRows();
    }
    Q_EMIT countChanged();
}

int MapClusterModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_rows.size());
}

QVariant MapClusterModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= int(m_rows.size()))
        return {};
    const auto &row = m_rows[size_t(index.row())];
    switch (role) {
    case LatitudeRole:
        return row.cluster.latitude;
    case LongitudeRole:
        return row.cluster.longitude;
    case CountRole:
        return row.cluster.count;
    case CoverRole:
        return row.coverId;
    case CoverSourceRole:
        return row.coverSource;
    case RegionKeyRole:
        return store::DiscoverStore::regionKey(row.cluster.bounds);
    case CoverLatitudeRole:
        return row.coverLatitude;
    case CoverLongitudeRole:
        return row.coverLongitude;
    default:
        return {};
    }
}

QHash<int, QByteArray> MapClusterModel::roleNames() const
{
    return {{LatitudeRole, "latitude"},       {LongitudeRole, "longitude"},     {CountRole, "itemCount"},
            {CoverRole, "cover"},             {CoverSourceRole, "coverSource"}, {RegionKeyRole, "regionKey"},
            {CoverLatitudeRole, "coverLatitude"}, {CoverLongitudeRole, "coverLongitude"}};
}

QString MapClusterModel::regionKey(double minLatitude, double minLongitude, double maxLatitude, double maxLongitude) const
{
    return store::DiscoverStore::regionKey({minLatitude, minLongitude, maxLatitude, maxLongitude});
}

QVariantMap MapClusterModel::get(int row) const
{
    if (row < 0 || row >= int(m_rows.size()))
        return {};
    const auto &r = m_rows[size_t(row)];
    return {{u"count"_s, r.cluster.count}, {u"cover"_s, r.coverId}, {u"regionKey"_s, store::DiscoverStore::regionKey(r.cluster.bounds)},
            {u"latitude"_s, r.cluster.latitude}, {u"longitude"_s, r.cluster.longitude}};
}

// MARK: - TagModel

TagModel::TagModel(QObject *parent)
    : QAbstractListModel(parent)
{
    observe(this, m_debounce, {u"tag", u"tagItem"});
    connect(&m_debounce, &QTimer::timeout, this, &TagModel::reload);
}

void TagModel::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    m_session = session;
    Q_EMIT sessionChanged();
    m_debounce.start(0);
}

void TagModel::setInUseOnly(bool value)
{
    if (m_inUseOnly == value)
        return;
    m_inUseOnly = value;
    Q_EMIT inUseOnlyChanged();
    m_debounce.start(0);
}

void TagModel::reload()
{
    beginResetModel();
    m_rows.clear();
    if (m_session) {
        try {
            for (auto &tag : store::DiscoverStore(m_session->store()).tags(m_inUseOnly)) {
                if (!m_inUseOnly && (!tag.isUserVisible || !tag.isUserAssignable))
                    continue;
                const QString etag = etagOf(m_session->store(), tag.coverFileId);
                m_rows.push_back({std::move(tag), etag});
            }
        } catch (const store::SqlError &error) {
            qCWarning(lcDiscoverUi) << error.message();
        }
    }
    endResetModel();
    Q_EMIT countChanged();
}

int TagModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_rows.size());
}

QVariant TagModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= int(m_rows.size()))
        return {};
    const auto &row = m_rows[size_t(index.row())];
    switch (role) {
    case TagIdRole:
        return row.tag.id;
    case NameRole:
        return row.tag.name;
    case ItemCountRole:
        return row.tag.itemCount;
    case CoverRole:
        return qint64(row.tag.coverFileId.value_or(0));
    case CoverEtagRole:
        return row.coverEtag;
    case ColorRole:
        return row.tag.color.isEmpty() || row.tag.color.startsWith(u'#') ? row.tag.color : u'#' + row.tag.color;
    case CanAssignRole:
        return row.tag.canAssign;
    default:
        return {};
    }
}

QHash<int, QByteArray> TagModel::roleNames() const
{
    return {{TagIdRole, "tagId"}, {NameRole, "name"},          {ItemCountRole, "itemCount"}, {CoverRole, "cover"},
            {CoverEtagRole, "coverEtag"}, {ColorRole, "tagColor"}, {CanAssignRole, "canAssign"}};
}

QVariantMap TagModel::get(int row) const
{
    if (row < 0 || row >= int(m_rows.size()))
        return {};
    const auto &r = m_rows[size_t(row)];
    return {{u"tagId"_s, r.tag.id}, {u"name"_s, r.tag.name}, {u"itemCount"_s, r.tag.itemCount}};
}

int TagModel::indexOfName(const QString &name) const
{
    const QString clean = name.trimmed();
    for (int i = 0; i < int(m_rows.size()); ++i) {
        if (m_rows[size_t(i)].tag.name.compare(clean, Qt::CaseInsensitive) == 0)
            return i;
    }
    return -1;
}

// MARK: - PersonModel

PersonModel::PersonModel(QObject *parent)
    : QAbstractListModel(parent)
{
    observe(this, m_debounce, {u"person"});
    connect(&m_debounce, &QTimer::timeout, this, &PersonModel::reload);
}

void PersonModel::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    m_session = session;
    Q_EMIT sessionChanged();
    m_debounce.start(0);
}

void PersonModel::setFilter(const QString &filter)
{
    if (m_filter == filter)
        return;
    m_filter = filter;
    Q_EMIT filterChanged();
    m_debounce.start(0);
}

void PersonModel::reload()
{
    beginResetModel();
    m_rows.clear();
    if (m_session) {
        try {
            for (auto &person : store::DiscoverStore(m_session->store()).people()) {
                if ((m_filter == u"named" && !person.isNamed()) || (m_filter == u"unnamed" && person.isNamed()))
                    continue;
                const QString etag = etagOf(m_session->store(), person.coverFileId);
                m_rows.push_back({std::move(person), etag});
            }
        } catch (const store::SqlError &error) {
            qCWarning(lcDiscoverUi) << error.message();
        }
    }
    endResetModel();
    Q_EMIT countChanged();
}

int PersonModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_rows.size());
}

QVariant PersonModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= int(m_rows.size()))
        return {};
    const auto &row = m_rows[size_t(index.row())];
    switch (role) {
    case NameRole:
        return row.person.name;
    case ItemCountRole:
        return row.person.itemCount;
    case CoverRole:
        return qint64(row.person.coverFileId.value_or(0));
    case CoverEtagRole:
        return row.coverEtag;
    case BoxRole:
        return row.person.coverBox ? QVariant(*row.person.coverBox) : QVariant(QRectF());
    case IsNamedRole:
        return row.person.isNamed();
    default:
        return {};
    }
}

QHash<int, QByteArray> PersonModel::roleNames() const
{
    return {{NameRole, "name"},          {ItemCountRole, "itemCount"}, {CoverRole, "cover"},
            {CoverEtagRole, "coverEtag"}, {BoxRole, "faceBox"},        {IsNamedRole, "isNamed"}};
}

// MARK: - FolderModel

FolderModel::FolderModel(QObject *parent)
    : QAbstractListModel(parent)
{
}

void FolderModel::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    m_session = session;
    Q_EMIT sessionChanged();
    reload();
}

void FolderModel::setPath(const QString &path)
{
    if (m_path == path)
        return;
    m_path = path;
    Q_EMIT pathChanged();
    reload();
}

QStringList FolderModel::roots() const
{
    if (!m_session)
        return {};
    QStringList result;
    for (QString folder : m_session->features().userConfig.photosSourceFolders) {
        while (folder.size() > 1 && folder.endsWith(u'/'))
            folder.chop(1);
        if (!folder.startsWith(u'/'))
            folder.prepend(u'/');
        if (!result.contains(folder))
            result.append(folder);
    }
    return result;
}

void FolderModel::reload()
{
    const auto generation = ++m_generation;
    if (!m_session) {
        beginResetModel();
        m_rows.clear();
        endResetModel();
        Q_EMIT countChanged();
        return;
    }
    m_loading = true;
    Q_EMIT loadingChanged();
    const auto connection = m_session->connection();
    const QString databasePath = m_session->databasePath();
    const QStringList nomedia = m_session->features().nomediaPaths;
    const QStringList roots = this->roots();
    const QString folder = m_path;
    auto future = QtConcurrent::run([=]() -> std::pair<std::vector<Row>, QString> {
        std::vector<Row> rows;
        QString error;
        try {
            store::AccountStore db(databasePath, store::Database::Mode::ReadOnly);
            store::DiscoverStore labels(db);
            QList<std::pair<QString, QString>> entries; // path, name
            if (folder.isEmpty()) {
                for (const auto &root : roots)
                    entries.append({root, root == u"/" ? QString() : root.section(u'/', -1)});
            } else {
                try {
                    for (const auto &entry : net::LabelsApi(connection).subfolders(folder, nomedia))
                        entries.append({entry.path, entry.name});
                } catch (const net::NetworkError &networkError) {
                    // Offline: the folders the index knows.
                    error = networkError.description();
                    const QString base = folder == u"/" ? QString() : folder;
                    for (const auto &name : labels.subfoldersFromIndex(folder))
                        entries.append({base + u'/' + name, name});
                }
            }
            const bool indexEmpty = db.count() == 0;
            for (const auto &[path, name] : entries) {
                Row row{path, name, labels.folderStats(path)};
                // Only folders with photos or videos (as the web's Folders view), unless the index is still empty.
                if (row.stats.count == 0 && !indexEmpty && !folder.isEmpty())
                    continue;
                rows.push_back(std::move(row));
            }
        } catch (const store::SqlError &sqlError) {
            error = sqlError.message();
        }
        return {std::move(rows), error};
    });
    future.then(this, [this, generation](const std::pair<std::vector<Row>, QString> &result) {
        if (generation != m_generation)
            return;
        beginResetModel();
        m_rows = result.first;
        endResetModel();
        m_loading = false;
        m_error = result.second;
        Q_EMIT countChanged();
        Q_EMIT loadingChanged();
    });
}

int FolderModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_rows.size());
}

QVariant FolderModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= int(m_rows.size()))
        return {};
    const auto &row = m_rows[size_t(index.row())];
    switch (role) {
    case PathRole:
        return row.path;
    case NameRole:
        return row.name.isEmpty() ? tr("All files") : row.name;
    case ItemCountRole:
        return row.stats.count;
    case CoverRole:
        return qint64(row.stats.coverFileId.value_or(0));
    case CoverEtagRole:
        return row.stats.coverEtag;
    default:
        return {};
    }
}

QHash<int, QByteArray> FolderModel::roleNames() const
{
    return {{PathRole, "path"}, {NameRole, "name"}, {ItemCountRole, "itemCount"}, {CoverRole, "cover"}, {CoverEtagRole, "coverEtag"}};
}

// MARK: - LabelActions

LabelActions::LabelActions(QObject *parent)
    : QObject(parent)
{
}

void LabelActions::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    if (m_discover)
        disconnect(m_discover, nullptr, this, nullptr);
    m_session = session;
    m_discover = core::Discover::of(session);
    if (m_discover) {
        connect(m_discover, &core::Discover::stateChanged, this, &LabelActions::stateChanged);
        connect(m_discover, &core::Discover::personRenamed, this, &LabelActions::personRenamed);
        connect(m_discover, &core::Discover::tagCreated, this, &LabelActions::tagCreated);
    }
    Q_EMIT sessionChanged();
    Q_EMIT stateChanged();
}

void LabelActions::refreshLabels(bool force)
{
    if (m_discover)
        m_discover->refreshLabels(force);
}

void LabelActions::refreshTag(qint64 tagId)
{
    if (m_discover)
        m_discover->refreshTag(tagId);
}

void LabelActions::refreshPerson(const QString &name)
{
    if (m_discover)
        m_discover->refreshPerson(name);
}

void LabelActions::renamePerson(const QString &name, const QString &newName)
{
    if (m_discover)
        m_discover->renamePerson(name, newName);
}

void LabelActions::loadAssignableTags()
{
    if (m_discover)
        m_discover->loadAssignableTags();
}

void LabelActions::changeTags(const QVariantList &fileIds, const QVariantList &addTagIds, const QVariantList &removeTagIds)
{
    if (m_discover)
        m_discover->changeTags(fileIds, addTagIds, removeTagIds);
}

void LabelActions::createTag(const QString &name, const QVariantList &fileIds)
{
    if (m_discover)
        m_discover->createTag(name, fileIds);
}

QVariantMap LabelActions::tagUsage(const QVariantList &fileIds)
{
    return m_discover ? m_discover->tagUsage(fileIds) : QVariantMap();
}

// MARK: - MapSettings

namespace MapKey {
const QString tileUrl = u"map/tileUrl"_s;
const QString placesMode = u"places/mode"_s;
} // namespace MapKey

MapSettings::MapSettings(QObject *parent)
    : QObject(parent)
{
    // server-verify: an organisation's tile server (policy map_tile_url) replaces the user's choice.
    if (const QString managed = core::Policy::load().mapTileUrl; isValidTileUrl(managed))
        m_managedTileUrl = managed;
    // Tiles are kept 30 days (SPEC §7.8); older ones are removed once per start, off the GUI thread.
    static bool pruned = false;
    if (!pruned) {
        pruned = true;
        const QString directory = cacheDirectory();
        (void)QtConcurrent::run([directory] { pruneTileCache(directory, 30); });
    }
}

QString MapSettings::defaultTileUrl()
{
    return u"https://tile.openstreetmap.org/{z}/{x}/{y}.png"_s;
}

QString MapSettings::tileUrl() const
{
    if (!m_managedTileUrl.isEmpty())
        return m_managedTileUrl;
    const QString value = QSettings().value(MapKey::tileUrl).toString().trimmed();
    return isValidTileUrl(value) ? value : defaultTileUrl();
}

void MapSettings::setTileUrl(const QString &url)
{
    const QString clean = url.trimmed();
    if (clean == tileUrl() || tileUrlManaged())
        return;
    if (clean.isEmpty() || clean == defaultTileUrl())
        QSettings().remove(MapKey::tileUrl);
    else if (isValidTileUrl(clean))
        QSettings().setValue(MapKey::tileUrl, clean);
    else
        return;
    Q_EMIT tileUrlChanged();
}

bool MapSettings::usesOpenStreetMap() const
{
    return QUrl(tileUrl()).host().endsWith(u"openstreetmap.org"_s);
}

QString MapSettings::userAgent()
{
    return net::userAgent();
}

QString MapSettings::cacheDirectory()
{
    return QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + u"/map-tiles"_s;
}

QString MapSettings::tileCacheDirectory() const
{
    const QString url = tileUrl();
    if (url == defaultTileUrl())
        return cacheDirectory() + u"/osm"_s;
    return cacheDirectory() + u'/' +
           QString::fromLatin1(QCryptographicHash::hash(url.toUtf8(), QCryptographicHash::Sha1).toHex().left(16));
}

QString MapSettings::placesMode() const
{
    return QSettings().value(MapKey::placesMode, u"map"_s).toString() == u"grid" ? u"grid"_s : u"map"_s;
}

void MapSettings::setPlacesMode(const QString &mode)
{
    const QString clean = mode == u"grid" ? u"grid"_s : u"map"_s;
    if (clean == placesMode())
        return;
    QSettings().setValue(MapKey::placesMode, clean);
    Q_EMIT placesModeChanged();
}

QString MapSettings::toPluginTemplate(const QString &url)
{
    QString result = url.trimmed();
    result.replace(u"{z}"_s, u"%z"_s).replace(u"{x}"_s, u"%x"_s).replace(u"{y}"_s, u"%y"_s);
    // Sub-domains and the retina suffix of Leaflet templates: the first sub-domain, standard tiles.
    result.replace(u"{s}"_s, u"a"_s).replace(u"{r}"_s, QString());
    return result;
}

bool MapSettings::isValidTileUrl(const QString &url)
{
    const QUrl parsed(url.trimmed());
    return parsed.isValid() && (parsed.scheme() == u"https" || parsed.scheme() == u"http") && !parsed.host().isEmpty() &&
           url.contains(u"{z}"_s) && url.contains(u"{x}"_s) && url.contains(u"{y}"_s);
}

void MapSettings::checkTileServer()
{
    const QString url = tileUrl();
    if (url == m_checkedUrl)
        return;
    m_checkedUrl = url;
    QString world = url;
    world.replace(u"{z}"_s, u"0"_s).replace(u"{x}"_s, u"0"_s).replace(u"{y}"_s, u"0"_s);
    world.replace(u"{s}"_s, u"a"_s).replace(u"{r}"_s, QString());
    auto future = QtConcurrent::run([world]() -> QString {
        net::Request request;
        request.url = QUrl(world);
        request.header("User-Agent", userAgent().toUtf8());
        request.timeoutMs = 20'000;
        try {
            const auto response = net::HttpClient::forCurrentThread().send(request);
            if (response.isSuccess())
                return {};
            return tr("the server answered with error %1").arg(response.status);
        } catch (const net::NetworkError &error) {
            return error.description();
        }
    });
    future.then(this, [this, url](const QString &error) {
        if (url != tileUrl())
            return;
        if (error != m_tileError) {
            m_tileError = error;
            Q_EMIT tileErrorChanged();
        }
    });
}

void MapSettings::pruneTileCache(const QString &directory, int days)
{
    const QDateTime limit = QDateTime::currentDateTimeUtc().addDays(-days);
    int removed = 0;
    QDirIterator it(directory, QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QFileInfo info(it.next());
        if (info.lastModified().toUTC() < limit && QFile::remove(info.filePath()))
            ++removed;
    }
    if (removed > 0)
        qCInfo(lcDiscoverUi) << "removed" << removed << "map tiles older than" << days << "days";
}

} // namespace ncp::ui
