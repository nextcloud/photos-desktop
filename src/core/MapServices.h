// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// What the travel globe asks other servers than the user's Nextcloud for (Apple §15.6; were in ui/GlobeModel):
//  - MapTileMosaic: the map tiles of one zoom level as one picture, from the configured tile server (OpenStreetMap by
//    default), each tile kept in a cache folder and asked for once;
//  - CountryLookup: the country of places the server names none for, from OpenStreetMap's Nominatim. Only after the
//    user asked (it sends the places' approximate location), and by Nominatim's usage policy: one request at a time
//    and at most one per second, the app's own User-Agent, every answer cached, at most 40 places per run.
// Both run on the thread that owns them (asynchronous requests of the app's HTTP client) and stop with it.

#pragma once

#include "domain/GlobeGeo.h"

#include <QImage>
#include <QObject>
#include <QTimer>
#include <QUrl>

#include <deque>
#include <memory>

class QNetworkReply;

namespace ncp::core {

class MapTileMosaic : public QObject
{
    Q_OBJECT

public:
    static constexpr int tileSize = 256;

    explicit MapTileMosaic(QObject *parent = nullptr);
    ~MapTileMosaic() override;

    /// Loads the 2^zoom × 2^zoom tiles of `urlTemplate` ("…/{z}/{x}/{y}.png") from `folder`, asking the server for
    /// those that are not there yet (and keeping them), and reports them as one picture. A load that is running is
    /// dropped.
    void load(const QString &urlTemplate, int zoom, const QString &folder);
    bool loading() const { return m_remaining > 0; }

Q_SIGNALS:
    /// `missing` tiles could not be had (they are water-coloured in the picture).
    void loaded(const QImage &mosaic, int missing);

private:
    void tileDone();
    void abort();

    QImage m_mosaic;
    int m_remaining = 0;
    int m_missing = 0;
    quint64 m_generation = 0;
    QList<QNetworkReply *> m_replies;
};

class CountryLookup : public QObject
{
    Q_OBJECT

public:
    struct Place
    {
        int id = 0;
        domain::GeoCoordinate coordinate;
    };
    static constexpr int maximumPerRun = 40;
    /// Nominatim's limit: never more often than this, whatever is asked for.
    static constexpr int minimumIntervalMs = 1000;

    explicit CountryLookup(QObject *parent = nullptr);
    ~CountryLookup() override;

    /// The service asked (tests name a local one).
    void setEndpoint(const QUrl &url) { m_endpoint = url; }
    /// The pause after an answer before the next request; at least `minimumIntervalMs`.
    void setInterval(int ms);
    /// Looks up the countries of up to `maximumPerRun` places, one after the other; places whose country is cached
    /// are not asked for. Nothing while a run is going on.
    void start(const QList<Place> &places);
    void cancel();
    bool running() const { return m_running; }

    /// The cached country code ("PT") of a coordinate, empty when it was never found.
    static QString cached(const domain::GeoCoordinate &coordinate);
    static void store(const domain::GeoCoordinate &coordinate, const QString &code);
    static QString cacheKey(const domain::GeoCoordinate &coordinate);

Q_SIGNALS:
    void runningChanged();
    /// The run is through: the cache has what was found.
    void finished();

private:
    void next();

    QUrl m_endpoint;
    std::deque<Place> m_queue;
    QTimer m_pause;
    bool m_running = false;
    QNetworkReply *m_reply = nullptr;
};

} // namespace ncp::core
