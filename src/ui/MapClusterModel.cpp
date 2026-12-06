// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "MapClusterModel.h"

#include "net/Client.h"
#include "net/Http.h"
#include "PreviewUrl.h"
#include "store/Sqlite.h"

#include <cmath>
#include <QElapsedTimer>
#include <QLoggingCategory>
#include <QtConcurrent/QtConcurrentRun>

Q_LOGGING_CATEGORY(lcDiscoverUi, "ncp.ui.discover")

using namespace Qt::StringLiterals;

namespace ncp::ui {

MapClusterModel::MapClusterModel(QObject *parent) : QAbstractListModel(parent)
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
    const auto clusters =
        m_clusterer->clusters(m_zoom, m_viewport, 96, 62); // markers are 58 px with their badge's overlap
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
    return {{LatitudeRole, "latitude"},
            {LongitudeRole, "longitude"},
            {CountRole, "itemCount"},
            {CoverRole, "cover"},
            {CoverSourceRole, "coverSource"},
            {RegionKeyRole, "regionKey"},
            {CoverLatitudeRole, "coverLatitude"},
            {CoverLongitudeRole, "coverLongitude"}};
}

QString MapClusterModel::regionKey(double minLatitude, double minLongitude, double maxLatitude,
                                   double maxLongitude) const
{
    return store::DiscoverStore::regionKey({minLatitude, minLongitude, maxLatitude, maxLongitude});
}

QVariantMap MapClusterModel::get(int row) const
{
    if (row < 0 || row >= int(m_rows.size()))
        return {};
    const auto &r = m_rows[size_t(row)];
    return {{u"count"_s, r.cluster.count},
            {u"cover"_s, r.coverId},
            {u"regionKey"_s, store::DiscoverStore::regionKey(r.cluster.bounds)},
            {u"latitude"_s, r.cluster.latitude},
            {u"longitude"_s, r.cluster.longitude}};
}

} // namespace ncp::ui
