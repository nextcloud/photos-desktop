// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "MapSettings.h"

#include "core/Policy.h"
#include "net/Client.h"
#include "net/Http.h"
#include "store/Sqlite.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QSettings>
#include <QStandardPaths>
#include <QtConcurrent/QtConcurrentRun>
#include <QUrl>

Q_DECLARE_LOGGING_CATEGORY(lcDiscoverUi) // defined in MapClusterModel.cpp

using namespace Qt::StringLiterals;

namespace ncp::ui {

namespace MapKey {
const QString tileUrl = u"map/tileUrl"_s;
const QString placesMode = u"places/mode"_s;
} // namespace MapKey

MapSettings::MapSettings(QObject *parent) : QObject(parent)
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
    return parsed.isValid() && (parsed.scheme() == u"https" || parsed.scheme() == u"http") &&
           !parsed.host().isEmpty() && url.contains(u"{z}"_s) && url.contains(u"{x}"_s) && url.contains(u"{y}"_s);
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
