// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// QML models of the Discover features (SPEC §7.8, SPEC-2026-11-27 §7.1 rows §7.8–§7.11): map clusters, tags, people,
// folders, the actions on them, and the map's settings. Queries run off the GUI thread and follow the account database.

#pragma once

#include "core/Discover.h"
#include "core/Session.h"
#include "domain/MapClusters.h"
#include "SessionBound.h"
#include "store/DiscoverStore.h"

#include <QAbstractListModel>
#include <QPointer>
#include <QQmlEngine>
#include <QTimer>

#include <memory>

namespace ncp::ui {

/// Clusters of the geotagged photos of the index for the visible part of the map (SPEC §7.8).
class MapClusterModel : public QAbstractListModel, public SessionBound
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)
    /// Geotagged photos in the index.
    Q_PROPERTY(int pointCount READ pointCount NOTIFY pointsChanged)
    Q_PROPERTY(bool loaded READ loaded NOTIFY pointsChanged)
    /// The rectangle around all geotagged photos: [minLat, minLon, maxLat, maxLon] (empty when there are none).
    Q_PROPERTY(QVariantList bounds READ bounds NOTIFY pointsChanged)
    /// Milliseconds the last clustering took (diagnostics, SPEC §10).
    Q_PROPERTY(double lastClusterMs READ lastClusterMs NOTIFY countChanged)

public:
    enum Roles {
        LatitudeRole = Qt::UserRole + 1,
        LongitudeRole,
        CountRole,
        CoverRole,
        CoverSourceRole,
        RegionKeyRole,
        CoverLatitudeRole,
        CoverLongitudeRole
    };
    explicit MapClusterModel(QObject *parent = nullptr);

    int pointCount() const { return m_clusterer ? m_clusterer->size() : 0; }
    bool loaded() const { return m_loaded; }
    QVariantList bounds() const;
    double lastClusterMs() const { return m_lastClusterMs; }

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    /// The visible part of the map and its zoom level; clusters follow.
    Q_INVOKABLE void setViewport(double minLatitude, double minLongitude, double maxLatitude, double maxLongitude,
                                 double zoom);
    /// The key of a region grid source (`MediaModel.source = "region"`).
    Q_INVOKABLE QString regionKey(double minLatitude, double minLongitude, double maxLatitude,
                                  double maxLongitude) const;
    Q_INVOKABLE QVariantMap get(int row) const;

Q_SIGNALS:
    void sessionChanged();
    void countChanged();
    void pointsChanged();

private:
    struct Row
    {
        qint64 key = 0;
        domain::MapCluster cluster;
        qint64 coverId = 0;
        QString coverSource;
        double coverLatitude = 0;
        double coverLongitude = 0;
    };
    void reload();
    void recluster();

    void emitSessionChanged() override { Q_EMIT sessionChanged(); }
    void sessionBound() override;
    std::shared_ptr<const domain::MapClusterer> m_clusterer;
    QStringList m_etags;
    QStringList m_mimeTypes;
    std::vector<Row> m_rows;
    domain::GeoRegion m_viewport;
    double m_zoom = -1;
    int m_level = -1;
    bool m_hasViewport = false;
    bool m_loaded = false;
    bool m_loading = false;
    bool m_loadAgain = false;
    double m_lastClusterMs = 0;
    QTimer m_reloadTimer;
};

} // namespace ncp::ui
