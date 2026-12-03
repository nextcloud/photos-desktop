// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// QML models of the Discover features (SPEC §7.8, SPEC-2026-11-27 §7.1 rows §7.8–§7.11): map clusters, tags, people,
// folders, the actions on them, and the map's settings. Queries run off the GUI thread and follow the account database.

#pragma once

#include "core/Discover.h"
#include "core/Session.h"
#include "domain/MapClusters.h"
#include "store/DiscoverStore.h"

#include <QAbstractListModel>
#include <QPointer>
#include <QQmlEngine>
#include <QRectF>
#include <QTimer>

#include <memory>

namespace ncp::ui {

/// Clusters of the geotagged photos of the index for the visible part of the map (SPEC §7.8).
class MapClusterModel : public QAbstractListModel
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

    core::Session *session() const { return m_session; }
    void setSession(core::Session *session);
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
    Q_INVOKABLE QString regionKey(double minLatitude, double minLongitude, double maxLatitude, double maxLongitude) const;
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

    QPointer<core::Session> m_session;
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

/// System tags of the account: those in use (Tags page) or all assignable ones (the tag picker).
class TagModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(bool inUseOnly READ inUseOnly WRITE setInUseOnly NOTIFY inUseOnlyChanged)
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)

public:
    enum Roles { TagIdRole = Qt::UserRole + 1, NameRole, ItemCountRole, CoverRole, CoverEtagRole, ColorRole, CanAssignRole };
    explicit TagModel(QObject *parent = nullptr);
    core::Session *session() const { return m_session; }
    void setSession(core::Session *session);
    bool inUseOnly() const { return m_inUseOnly; }
    void setInUseOnly(bool value);
    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    Q_INVOKABLE QVariantMap get(int row) const;
    /// The row of the tag with this name (case-insensitive), or -1.
    Q_INVOKABLE int indexOfName(const QString &name) const;

Q_SIGNALS:
    void sessionChanged();
    void inUseOnlyChanged();
    void countChanged();

private:
    void reload();
    struct Row
    {
        store::TagRow tag;
        QString coverEtag;
    };
    QPointer<core::Session> m_session;
    bool m_inUseOnly = true;
    std::vector<Row> m_rows;
    QTimer m_debounce;
};

/// People (Recognize face clusters): named ones, unnamed ones, or all.
class PersonModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    /// "named", "unnamed" or "all".
    Q_PROPERTY(QString filter READ filter WRITE setFilter NOTIFY filterChanged)
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)

public:
    enum Roles { NameRole = Qt::UserRole + 1, ItemCountRole, CoverRole, CoverEtagRole, BoxRole, IsNamedRole };
    explicit PersonModel(QObject *parent = nullptr);
    core::Session *session() const { return m_session; }
    void setSession(core::Session *session);
    QString filter() const { return m_filter; }
    void setFilter(const QString &filter);
    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

Q_SIGNALS:
    void sessionChanged();
    void filterChanged();
    void countChanged();

private:
    void reload();
    struct Row
    {
        store::PersonRow person;
        QString coverEtag;
    };
    QPointer<core::Session> m_session;
    QString m_filter = QStringLiteral("all");
    std::vector<Row> m_rows;
    QTimer m_debounce;
};

/// The subfolders of a folder of the timeline (SPEC §7.11): a Depth-1 listing, `.nomedia` folders left out, only
/// folders with media in the index. The empty path lists the timeline folders themselves.
class FolderModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(QString path READ path WRITE setPath NOTIFY pathChanged)
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
    /// Set when the server could not be asked (the folders then come from the index).
    Q_PROPERTY(QString error READ error NOTIFY loadingChanged)
    /// The timeline folders (the roots of the browser).
    Q_PROPERTY(QStringList roots READ roots NOTIFY sessionChanged)

public:
    enum Roles { PathRole = Qt::UserRole + 1, NameRole, ItemCountRole, CoverRole, CoverEtagRole };
    explicit FolderModel(QObject *parent = nullptr);
    core::Session *session() const { return m_session; }
    void setSession(core::Session *session);
    QString path() const { return m_path; }
    void setPath(const QString &path);
    bool loading() const { return m_loading; }
    QString error() const { return m_error; }
    QStringList roots() const;
    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    Q_INVOKABLE void reload();

    struct Row
    {
        QString path;
        QString name;
        store::FolderStats stats;
    };

Q_SIGNALS:
    void sessionChanged();
    void pathChanged();
    void countChanged();
    void loadingChanged();

private:
    QPointer<core::Session> m_session;
    QString m_path;
    std::vector<Row> m_rows;
    bool m_loading = false;
    QString m_error;
    quint64 m_generation = 0;
};

/// The Discover actions for QML (people, tags), on the session's `core::Discover`.
class LabelActions : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    /// `core::Discover::PeopleState`: 0 unknown, 1 ready, 2 the server does not let apps read people, 3 failed.
    Q_PROPERTY(int peopleState READ peopleState NOTIFY stateChanged)
    Q_PROPERTY(bool refreshing READ refreshing NOTIFY stateChanged)

public:
    explicit LabelActions(QObject *parent = nullptr);
    core::Session *session() const { return m_session; }
    void setSession(core::Session *session);
    int peopleState() const { return m_discover ? m_discover->peopleState() : 0; }
    bool refreshing() const { return m_discover && m_discover->refreshing(); }

    Q_INVOKABLE void refreshLabels(bool force = false);
    Q_INVOKABLE void refreshTag(qint64 tagId);
    Q_INVOKABLE void refreshPerson(const QString &name);
    Q_INVOKABLE void renamePerson(const QString &name, const QString &newName);
    Q_INVOKABLE void loadAssignableTags();
    Q_INVOKABLE void changeTags(const QVariantList &fileIds, const QVariantList &addTagIds, const QVariantList &removeTagIds);
    Q_INVOKABLE void createTag(const QString &name, const QVariantList &fileIds);
    Q_INVOKABLE QVariantMap tagUsage(const QVariantList &fileIds);

Q_SIGNALS:
    void sessionChanged();
    void stateChanged();
    void personRenamed(const QString &name, const QString &newName);
    void tagCreated(qint64 tagId, const QString &name);

private:
    QPointer<core::Session> m_session;
    QPointer<core::Discover> m_discover;
};

/// The map's settings (Settings › Map) and what the Qt Location OSM plugin needs from them (SPEC §7.8): the tile URL
/// template, the app's User-Agent, the tile cache (pruned after 30 days), the Places mode (Map | Grid, Apple §19.1).
class MapSettings : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(QString tileUrl READ tileUrl WRITE setTileUrl NOTIFY tileUrlChanged)
    Q_PROPERTY(QString defaultTileUrl READ defaultTileUrl CONSTANT)
    /// `tileUrl` in the plugin's form (`%z/%x/%y`).
    Q_PROPERTY(QString pluginTileUrl READ pluginTileUrl NOTIFY tileUrlChanged)
    Q_PROPERTY(bool usesOpenStreetMap READ usesOpenStreetMap NOTIFY tileUrlChanged)
    Q_PROPERTY(QString userAgent READ userAgent CONSTANT)
    Q_PROPERTY(QString cacheDirectory READ cacheDirectory CONSTANT)
    /// The tile cache of the current template (the plugin's cache does not know the URL a tile came from).
    Q_PROPERTY(QString tileCacheDirectory READ tileCacheDirectory NOTIFY tileUrlChanged)
    /// "map" or "grid".
    Q_PROPERTY(QString placesMode READ placesMode WRITE setPlacesMode NOTIFY placesModeChanged)
    /// Why the tile server refused the last check (empty when it answered).
    Q_PROPERTY(QString tileError READ tileError NOTIFY tileErrorChanged)
    /// server-verify: the tile URL comes from the policy `map_tile_url` (SPEC §5.1.9) and can't be changed.
    Q_PROPERTY(bool tileUrlManaged READ tileUrlManaged CONSTANT)

public:
    explicit MapSettings(QObject *parent = nullptr);

    QString tileUrl() const;
    void setTileUrl(const QString &url);
    static QString defaultTileUrl();
    QString pluginTileUrl() const { return toPluginTemplate(tileUrl()); }
    bool tileUrlManaged() const { return !m_managedTileUrl.isEmpty(); }
    bool usesOpenStreetMap() const;
    static QString userAgent();
    static QString cacheDirectory();
    QString tileCacheDirectory() const;
    QString placesMode() const;
    void setPlacesMode(const QString &mode);

    /// `{z}/{x}/{y}` (and `{s}`, `{r}`) templates to the OSM plugin's `%z/%x/%y`.
    static QString toPluginTemplate(const QString &url);
    /// Whether a template is usable: http(s) with `{z}`, `{x}` and `{y}`.
    Q_INVOKABLE static bool isValidTileUrl(const QString &url);
    /// Deletes cached tiles older than `days` (on a pool thread).
    static void pruneTileCache(const QString &directory, int days = 30);

    QString tileError() const { return m_tileError; }
    /// Asks the tile server for the world tile (0/0/0) once per template, so the map can say when tiles are refused.
    Q_INVOKABLE void checkTileServer();

Q_SIGNALS:
    void tileUrlChanged();
    void placesModeChanged();
    void tileErrorChanged();

private:
    QString m_managedTileUrl; // server-verify: policy map_tile_url
    QString m_tileError;
    QString m_checkedUrl;
};

} // namespace ncp::ui
