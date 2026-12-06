// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The travel globe and countries (Apple §15.6, Apple TG-1…TG-3) for QML: the travel history of the library
// (`domain::GlobeTravel`), a year filter, the stats line ("37 countries · 412,000 km"), trips newest first, places,
// legs and the countries visited, per continent.
//
// The globe's picture is an equirectangular texture made on the device: the configured map tiles (OpenStreetMap by
// default, zoom 3, cached on disk) reprojected from Web Mercator, with the trips' legs drawn as great circles (wider
// the more trips used them, brighter the more recent), the places as dots and home as a ring. Qt Quick 3D wraps it
// around a sphere; without Qt Quick 3D the page shows the flat map with the same legs.
//
// Countries come from the server's place data; for places without one, "Look Up Countries" asks OpenStreetMap's
// Nominatim (only after the user asked, since it sends the places' approximate location; at most 40 places per run,
// one request every 1.5 s, answers cached on this computer by 0.1° coordinate).

#pragma once

#include "core/Session.h"
#include "domain/GlobeTravel.h"
#include "SessionBound.h"

#include <QImage>
#include <QObject>
#include <QPointer>
#include <QQmlEngine>
#include <QTimer>
#include <QVariant>

#include <deque>
#include <memory>

class QNetworkAccessManager;

namespace ncp::ui {

class GlobeModel : public QObject, public SessionBound
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY changed)
    /// 0: all years.
    Q_PROPERTY(int year READ year WRITE setYear NOTIFY changed)
    Q_PROPERTY(QVariantList years READ years NOTIFY changed)
    Q_PROPERTY(QString statsText READ statsText NOTIFY changed)
    Q_PROPERTY(QVariantMap stats READ stats NOTIFY changed)
    /// [{id, title, dates, distance, count, cover, items, latitude, longitude}], newest first.
    Q_PROPERTY(QVariantList trips READ trips NOTIFY changed)
    /// [{id, name, latitude, longitude, count, isHome, cover}], most photos first.
    Q_PROPERTY(QVariantList places READ places NOTIFY changed)
    /// [{from: [lat, lon], to: [lat, lon], count, latest, path: [[lat, lon]…]}] (great-circle points).
    Q_PROPERTY(QVariantList legs READ legs NOTIFY changed)
    /// [{continent, countries: [{code, flag, name, years, count, items}]}].
    Q_PROPERTY(QVariantList continents READ continents NOTIFY changed)
    Q_PROPERTY(int countryCount READ countryCount NOTIFY changed)
    Q_PROPERTY(double worldShare READ worldShare NOTIFY changed)
    Q_PROPERTY(QVariantMap home READ home NOTIFY changed)
    Q_PROPERTY(QString textureSource READ textureSource NOTIFY textureChanged)
    Q_PROPERTY(bool has3D READ has3D CONSTANT)
    Q_PROPERTY(int placesWithoutCountry READ placesWithoutCountry NOTIFY changed)
    Q_PROPERTY(bool lookingUp READ lookingUp NOTIFY lookupChanged)

public:
    explicit GlobeModel(QObject *parent = nullptr);
    ~GlobeModel() override;

    bool loading() const { return m_loading; }
    int year() const { return m_year; }
    void setYear(int year);
    QVariantList years() const;
    QString statsText() const;
    QVariantMap stats() const;
    QVariantList trips() const { return m_trips; }
    QVariantList places() const { return m_places; }
    QVariantList legs() const { return m_legs; }
    QVariantList continents() const { return m_continents; }
    int countryCount() const { return m_countryCount; }
    double worldShare() const { return domain::GlobeTravel::worldShare(m_countryCount); }
    QVariantMap home() const;
    QString textureSource() const { return m_textureSource; }
    bool has3D() const;
    int placesWithoutCountry() const;
    bool lookingUp() const { return !m_lookups.empty(); }

    Q_INVOKABLE void reload();
    /// Asks Nominatim for the countries of the places the server has none for (see the class comment).
    Q_INVOKABLE void lookUpCountries();
    /// Comma-separated file ids of a place / trip / country (in the year shown), for a grid.
    Q_INVOKABLE QString placeItems(int place) const;
    Q_INVOKABLE QString tripItems(int trip) const;
    Q_INVOKABLE QString countryItems(const QString &code) const;

    /// A great circle between two coordinates as `segments + 1` points.
    static QList<domain::GeoCoordinate> greatCircle(const domain::GeoCoordinate &a, const domain::GeoCoordinate &b, int segments = 48);
    /// Reprojects a Web-Mercator world picture (square) to an equirectangular one of `size`.
    static QImage equirectangular(const QImage &mercator, const QSize &size);
    /// The continent of a country code ("Europe", …; translated), "Other" for unknown codes.
    static QString continent(const QString &code);

Q_SIGNALS:
    void sessionChanged();
    void changed();
    void textureChanged();
    void lookupChanged();
    void failed(const QString &message);

private:
    void rebuild();
    void renderTexture();
    void loadBaseMap();
    void lookUpNext();
    QHash<int, QString> cachedCountries(const domain::GlobeTravel &history) const;

    void emitSessionChanged() override { Q_EMIT sessionChanged(); }
    void sessionAssigned() override;
    void sessionBound() override;
    bool m_loading = false;
    /// A reload asked for while one runs: runs again once it is done (its data may be stale).
    bool m_loadAgain = false;
    /// Counts loads; a finished load for an earlier account (or replaced load) is dropped.
    quint64 m_loadGeneration = 0;
    int m_year = 0;
    std::shared_ptr<domain::GlobeTravel> m_history;
    QVariantList m_trips, m_places, m_legs, m_continents;
    int m_countryCount = 0;
    QImage m_baseMap;
    bool m_baseMapRequested = false;
    QString m_textureSource;
    quint64 m_textureGeneration = 0;
    QNetworkAccessManager *m_network = nullptr;
    struct Lookup
    {
        int place;
        domain::GeoCoordinate coordinate;
    };
    std::deque<Lookup> m_lookups;
    QTimer m_lookupTimer;
};

} // namespace ncp::ui
