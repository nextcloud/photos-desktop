// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The map's settings (Settings › Map) and what the Qt Location OSM plugin needs from them (SPEC §7.8): the tile URL
// template, the app's User-Agent, the tile cache (pruned after 30 days), the Places mode (Map | Grid, Apple §19.1).

#pragma once

#include "core/Discover.h"
#include "core/Session.h"

#include <QQmlEngine>

namespace ncp::ui {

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
