// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "MapServices.h"

#include "net/Client.h"
#include "net/Http.h"

#include <QColor>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QNetworkReply>
#include <QPainter>
#include <QSettings>
#include <QUrlQuery>

#include <algorithm>
#include <cmath>

Q_LOGGING_CATEGORY(lcMapServices, "ncp.map")

using namespace Qt::StringLiterals;

namespace ncp::core {

namespace {
/// A request to a server that is not the user's Nextcloud: the app's User-Agent (the tile and Nominatim usage
/// policies ask for one that identifies the application), no credentials.
net::Request foreignRequest(const QUrl &url)
{
    net::Request request;
    request.url = url;
    request.header("User-Agent", net::userAgent().toUtf8());
    request.timeoutMs = 30'000;
    return request;
}
} // namespace

// MARK: - Tiles

MapTileMosaic::MapTileMosaic(QObject *parent) : QObject(parent) {}

MapTileMosaic::~MapTileMosaic()
{
    abort();
}

void MapTileMosaic::abort()
{
    ++m_generation;
    m_remaining = 0;
    for (QNetworkReply *reply : std::exchange(m_replies, {})) {
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
    }
}

void MapTileMosaic::load(const QString &urlTemplate, int zoom, const QString &folder)
{
    abort();
    const quint64 generation = m_generation;
    QDir().mkpath(folder);
    const int count = 1 << std::clamp(zoom, 0, 6);
    m_mosaic = QImage(QSize(count * tileSize, count * tileSize), QImage::Format_RGB32);
    m_mosaic.fill(QColor(u"#aad3df"_s)); // OSM's water colour where a tile is missing
    m_missing = 0;
    m_remaining = count * count;
    const auto place = [this](int x, int y, const QImage &tile) {
        QPainter painter(&m_mosaic);
        painter.drawImage(QRect(x * tileSize, y * tileSize, tileSize, tileSize), tile);
    };
    for (int x = 0; x < count; ++x) {
        for (int y = 0; y < count; ++y) {
            const QString file = folder + u"/%1-%2-%3.png"_s.arg(zoom).arg(x).arg(y);
            if (const QImage kept(file); !kept.isNull()) {
                place(x, y, kept);
                --m_remaining;
                continue;
            }
            QString url = urlTemplate;
            url.replace(u"{z}"_s, QString::number(zoom))
                .replace(u"{x}"_s, QString::number(x))
                .replace(u"{y}"_s, QString::number(y));
            QNetworkReply *reply = net::HttpClient::forCurrentThread().start(foreignRequest(QUrl(url)));
            m_replies.append(reply);
            connect(reply, &QNetworkReply::finished, this, [this, reply, file, place, x, y, generation] {
                reply->deleteLater();
                if (generation != m_generation)
                    return;
                m_replies.removeOne(reply);
                const QByteArray data = reply->readAll();
                QImage tile;
                if (reply->error() == QNetworkReply::NoError && tile.loadFromData(data)) {
                    QFile out(file);
                    if (out.open(QIODevice::WriteOnly))
                        out.write(data);
                    place(x, y, tile);
                } else {
                    ++m_missing;
                }
                --m_remaining;
                tileDone();
            });
        }
    }
    // Everything was in the cache: reported from the event loop, as a load from the network is.
    if (m_remaining == 0) {
        QMetaObject::invokeMethod(
            this,
            [this, generation] {
                if (generation == m_generation)
                    tileDone();
            },
            Qt::QueuedConnection);
    }
}

void MapTileMosaic::tileDone()
{
    if (m_remaining > 0)
        return;
    const QImage mosaic = std::exchange(m_mosaic, {});
    Q_EMIT loaded(mosaic, m_missing);
}

// MARK: - Countries

CountryLookup::CountryLookup(QObject *parent)
    : QObject(parent), m_endpoint(u"https://nominatim.openstreetmap.org/reverse"_s)
{
    m_pause.setSingleShot(true);
    m_pause.setTimerType(Qt::PreciseTimer); // a coarse timer may fire early, and the limit is the service's
    m_pause.setInterval(1500);
    connect(&m_pause, &QTimer::timeout, this, &CountryLookup::next);
}

CountryLookup::~CountryLookup()
{
    cancel();
}

void CountryLookup::setInterval(int ms)
{
    m_pause.setInterval(std::max(ms, minimumIntervalMs));
}

QString CountryLookup::cacheKey(const domain::GeoCoordinate &coordinate)
{
    // A tenth of a degree (about 10 km): the country of the neighbourhood, and nothing more exact is kept.
    return u"globe/countries/%1,%2"_s.arg(std::round(coordinate.latitude * 10) / 10, 0, 'f', 1)
        .arg(std::round(coordinate.longitude * 10) / 10, 0, 'f', 1);
}

QString CountryLookup::cached(const domain::GeoCoordinate &coordinate)
{
    return QSettings().value(cacheKey(coordinate)).toString();
}

void CountryLookup::store(const domain::GeoCoordinate &coordinate, const QString &code)
{
    QSettings().setValue(cacheKey(coordinate), code);
}

void CountryLookup::start(const QList<Place> &places)
{
    if (m_running)
        return;
    for (const auto &place : places) {
        if (int(m_queue.size()) >= maximumPerRun)
            break;
        m_queue.push_back(place);
    }
    m_running = true;
    Q_EMIT runningChanged();
    // After the pause when a run ended a moment ago: one request per second also across runs.
    if (!m_pause.isActive())
        next();
}

void CountryLookup::cancel()
{
    m_queue.clear();
    if (m_reply) {
        m_reply->disconnect(this);
        m_reply->abort();
        m_reply->deleteLater();
        m_reply = nullptr;
    }
    if (m_running) {
        m_running = false;
        Q_EMIT runningChanged();
    }
}

void CountryLookup::next()
{
    if (!m_running)
        return;
    // What the cache has is not asked for (also a place next to one that was just looked up).
    while (!m_queue.empty() && !cached(m_queue.front().coordinate).isEmpty())
        m_queue.pop_front();
    if (m_queue.empty()) {
        m_running = false;
        Q_EMIT runningChanged();
        Q_EMIT finished();
        return;
    }
    const Place place = m_queue.front();
    m_queue.pop_front();
    QUrl url = m_endpoint;
    QUrlQuery query;
    query.addQueryItem(u"format"_s, u"jsonv2"_s);
    query.addQueryItem(u"zoom"_s, u"3"_s); // the country, nothing closer
    query.addQueryItem(u"lat"_s, QString::number(place.coordinate.latitude, 'f', 2));
    query.addQueryItem(u"lon"_s, QString::number(place.coordinate.longitude, 'f', 2));
    url.setQuery(query);
    m_reply = net::HttpClient::forCurrentThread().start(foreignRequest(url));
    connect(m_reply, &QNetworkReply::finished, this, [this, place] {
        QNetworkReply *reply = std::exchange(m_reply, nullptr);
        reply->deleteLater();
        if (reply->error() == QNetworkReply::NoError) {
            const auto json = QJsonDocument::fromJson(reply->readAll()).object();
            const QString code = json.value(u"address"_s).toObject().value(u"country_code"_s).toString().toUpper();
            if (code.size() == 2)
                store(place.coordinate, code);
        } else {
            qCInfo(lcMapServices) << "country lookup failed:" << reply->errorString();
        }
        // The pause runs after the last answer too, so the next run does not come too soon.
        m_pause.start();
    });
}

} // namespace ncp::core
