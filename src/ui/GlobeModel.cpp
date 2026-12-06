// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported in spirit from photos-apple: PhotosAppUI/Places/TravelScreens.swift (stats line, trips, countries) and
// PhotosStore/Queries/TravelQueries.swift.

#include "GlobeModel.h"

#include "domain/DateText.h"
#include "MapSettings.h"
#include "PreviewUrl.h"
#include "store/AccountStore.h"
#include "ThenNowModel.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QLoggingCategory>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPainter>
#include <QPainterPath>
#include <QSettings>
#include <QUrl>
#include <QUrlQuery>
#include <QtConcurrent/QtConcurrentRun>

#include <cmath>
#include <numbers>

Q_LOGGING_CATEGORY(lcGlobe, "ncp.globe")

using namespace Qt::StringLiterals;

namespace ncp::ui {

namespace {

constexpr int tileZoom = 3;
constexpr int tileSize = 256;
constexpr int maximumLookups = 40;
const QSize textureSize(2048, 1024);
constexpr double degrees = std::numbers::pi / 180;

QString cacheFolder()
{
    return MapSettings::cacheDirectory() + u"/globe"_s;
}

QString countryCacheKey(const domain::GeoCoordinate &coordinate)
{
    return u"globe/countries/%1,%2"_s.arg(std::round(coordinate.latitude * 10) / 10, 0, 'f', 1).arg(std::round(coordinate.longitude * 10) / 10, 0, 'f', 1);
}

QString dateRange(double start, double end)
{
    return domain::DateRangeLabel::string(QDateTime::fromSecsSinceEpoch(qint64(start)), QDateTime::fromSecsSinceEpoch(qint64(end)));
}

QString distanceText(double metres)
{
    const QLocale locale;
    if (locale.measurementSystem() == QLocale::ImperialUSSystem || locale.measurementSystem() == QLocale::ImperialUKSystem)
        return QCoreApplication::translate("GlobeModel", "%1 mi").arg(locale.toString(std::round(metres / 1609.344), 'f', 0));
    return QCoreApplication::translate("GlobeModel", "%1 km").arg(locale.toString(std::round(metres / 1000), 'f', 0));
}

QString itemList(const QList<qint64> &ids)
{
    QStringList parts;
    parts.reserve(ids.size());
    for (const auto id : ids)
        parts.append(QString::number(id));
    return parts.join(u',');
}

/// Equirectangular pixel of a coordinate.
QPointF pixel(const domain::GeoCoordinate &c, const QSize &size)
{
    return QPointF((c.longitude + 180) / 360 * size.width(), (90 - c.latitude) / 180 * size.height());
}

/// The base map without tiles: ocean, land-less, with a graticule.
QImage plainBase()
{
    QImage image(textureSize, QImage::Format_RGB32);
    image.fill(QColor(u"#1d4f7a"_s));
    QPainter painter(&image);
    painter.setPen(QPen(QColor(255, 255, 255, 40), 1));
    for (int lon = -180; lon <= 180; lon += 30)
        painter.drawLine(pixel({90, double(lon)}, textureSize), pixel({-90, double(lon)}, textureSize));
    for (int lat = -60; lat <= 60; lat += 30)
        painter.drawLine(pixel({double(lat), -180}, textureSize), pixel({double(lat), 180}, textureSize));
    return image;
}

} // namespace

QList<domain::GeoCoordinate> GlobeModel::greatCircle(const domain::GeoCoordinate &a, const domain::GeoCoordinate &b, int segments)
{
    // Spherical linear interpolation between the two points' unit vectors.
    auto vector = [](const domain::GeoCoordinate &c) {
        const double lat = c.latitude * degrees, lon = c.longitude * degrees;
        return std::array<double, 3>{std::cos(lat) * std::cos(lon), std::cos(lat) * std::sin(lon), std::sin(lat)};
    };
    const auto va = vector(a), vb = vector(b);
    const double dot = std::clamp(va[0] * vb[0] + va[1] * vb[1] + va[2] * vb[2], -1.0, 1.0);
    const double omega = std::acos(dot);
    QList<domain::GeoCoordinate> points;
    for (int i = 0; i <= segments; ++i) {
        const double t = double(i) / segments;
        double wa = 1 - t, wb = t;
        if (omega > 1e-9) {
            wa = std::sin((1 - t) * omega) / std::sin(omega);
            wb = std::sin(t * omega) / std::sin(omega);
        }
        const double x = wa * va[0] + wb * vb[0], y = wa * va[1] + wb * vb[1], z = wa * va[2] + wb * vb[2];
        points.append({std::atan2(z, std::hypot(x, y)) / degrees, std::atan2(y, x) / degrees});
    }
    return points;
}

QImage GlobeModel::equirectangular(const QImage &mercator, const QSize &size)
{
    QImage result(size, QImage::Format_RGB32);
    const QImage source = mercator.convertToFormat(QImage::Format_RGB32);
    const double side = source.width();
    const QRgb polar = qRgb(226, 232, 236);
    for (int y = 0; y < size.height(); ++y) {
        const double latitude = 90 - (y + 0.5) / size.height() * 180;
        auto *line = reinterpret_cast<QRgb *>(result.scanLine(y));
        if (std::abs(latitude) > 85.05) {
            std::fill(line, line + size.width(), polar);
            continue;
        }
        const double phi = latitude * degrees;
        const double my = (1 - std::log(std::tan(phi) + 1 / std::cos(phi)) / std::numbers::pi) / 2 * side;
        const int sy = std::clamp(int(my), 0, source.height() - 1);
        const auto *sourceLine = reinterpret_cast<const QRgb *>(source.constScanLine(sy));
        for (int x = 0; x < size.width(); ++x) {
            const int sx = std::clamp(int((x + 0.5) / size.width() * side), 0, source.width() - 1);
            line[x] = sourceLine[sx];
        }
    }
    return result;
}

QString GlobeModel::continent(const QString &code)
{
    static const QHash<QString, int> table = [] {
        QHash<QString, int> map;
        const char *groups[] = {
            // 0 Europe
            "AD AL AT AX BA BE BG BY CH CY CZ DE DK EE ES FI FO FR GB GG GI GR HR HU IE IM IS IT JE LI LT LU LV MC MD ME MK MT NL NO "
            "PL PT RO RS RU SE SI SJ SK SM UA VA XK",
            // 1 Asia
            "AE AF AM AZ BD BH BN BT CN GE HK ID IL IN IQ IR JO JP KG KH KP KR KW KZ LA LB LK MM MN MO MV MY NP OM PH PK PS QA SA SG "
            "SY TH TJ TL TM TR TW UZ VN YE",
            // 2 Africa
            "AO BF BI BJ BW CD CF CG CI CM CV DJ DZ EG EH ER ET GA GH GM GN GQ GW KE KM LR LS LY MA MG ML MR MU MW MZ NA NE NG RE RW "
            "SC SD SH SL SN SO SS ST SZ TD TG TN TZ UG YT ZA ZM ZW",
            // 3 North America
            "AG AI AW BB BL BM BQ BS BZ CA CR CU CW DM DO GD GL GP GT HN HT JM KN KY LC MF MQ MS MX NI PA PM PR SV SX TC TT US VC VG "
            "VI",
            // 4 South America
            "AR BO BR CL CO EC FK GF GY PE PY SR UY VE",
            // 5 Oceania
            "AS AU CK FJ FM GU KI MH MP NC NF NR NU NZ PF PG PN PW SB TK TO TV UM VU WF WS",
            // 6 Antarctica
            "AQ BV GS HM TF"};
        for (int group = 0; group < int(std::size(groups)); ++group) {
            for (const auto &part : QString::fromLatin1(groups[group]).split(u' ', Qt::SkipEmptyParts))
                map.insert(part, group);
        }
        return map;
    }();
    switch (table.value(code.toUpper(), -1)) {
    case 0:
        return QCoreApplication::translate("GlobeModel", "Europe");
    case 1:
        return QCoreApplication::translate("GlobeModel", "Asia");
    case 2:
        return QCoreApplication::translate("GlobeModel", "Africa");
    case 3:
        return QCoreApplication::translate("GlobeModel", "North America");
    case 4:
        return QCoreApplication::translate("GlobeModel", "South America");
    case 5:
        return QCoreApplication::translate("GlobeModel", "Oceania");
    case 6:
        return QCoreApplication::translate("GlobeModel", "Antarctica");
    }
    return QCoreApplication::translate("GlobeModel", "Other");
}

GlobeModel::GlobeModel(QObject *parent)
    : QObject(parent)
    , m_network(new QNetworkAccessManager(this))
{
    m_lookupTimer.setSingleShot(true);
    m_lookupTimer.setInterval(1500); // Nominatim allows one request per second
    connect(&m_lookupTimer, &QTimer::timeout, this, &GlobeModel::lookUpNext);
}

GlobeModel::~GlobeModel() = default;

bool GlobeModel::has3D() const
{
#ifdef NCP_HAVE_QUICK3D
    return qEnvironmentVariableIsEmpty("NCP_GLOBE_FLAT");
#else
    return false;
#endif
}

void GlobeModel::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    m_session = session;
    // Another account: nothing of the previous one stays, also not a load still running for it.
    ++m_loadGeneration;
    m_loading = false;
    m_loadAgain = false;
    m_history.reset();
    m_lookups.clear();
    rebuild();
    Q_EMIT sessionChanged();
    reload();
}

void GlobeModel::setYear(int year)
{
    if (year == m_year)
        return;
    m_year = year;
    rebuild();
}

void GlobeModel::reload()
{
    if (!m_session)
        return;
    if (m_loading) {
        m_loadAgain = true;
        return;
    }
    m_loading = true;
    const quint64 generation = ++m_loadGeneration;
    Q_EMIT changed();
    const QString path = m_session->databasePath();
    QtConcurrent::run([path] {
        try {
            store::AccountStore store(path, store::Database::Mode::ReadOnly);
            return std::make_shared<domain::GlobeTravel>(ThenNowModel::readLocated(store));
        } catch (const store::SqlError &error) {
            qCWarning(lcGlobe) << error.message();
            return std::make_shared<domain::GlobeTravel>();
        }
    }).then(this, [this, generation](const std::shared_ptr<domain::GlobeTravel> &history) {
        if (generation != m_loadGeneration)
            return; // read for the account before
        m_loading = false;
        m_history = std::make_shared<domain::GlobeTravel>(history->assigningCountries(cachedCountries(*history)));
        rebuild();
        loadBaseMap();
        if (m_loadAgain) {
            m_loadAgain = false;
            reload();
        }
    });
}

QHash<int, QString> GlobeModel::cachedCountries(const domain::GlobeTravel &history) const
{
    QHash<int, QString> codes;
    QSettings settings;
    for (const auto &place : history.placesWithoutCountry()) {
        const QString code = settings.value(countryCacheKey(place.coordinate)).toString();
        if (!code.isEmpty())
            codes.insert(place.id, code);
    }
    return codes;
}

QVariantList GlobeModel::years() const
{
    QVariantList list;
    if (m_history) {
        for (const int year : m_history->years())
            list.append(year);
    }
    return list;
}

QVariantMap GlobeModel::stats() const
{
    if (!m_history)
        return {};
    const auto s = m_history->stats(m_year > 0 ? std::optional<int>(m_year) : std::nullopt);
    QVariantMap map{{u"countries"_s, s.countries}, {u"places"_s, s.places}, {u"trips"_s, s.trips},
                    {u"distance"_s, s.distance},   {u"items"_s, s.items},   {u"distanceText"_s, distanceText(s.distance)}};
    if (s.farthest) {
        map.insert(u"farthest"_s, m_history->places()[size_t(s.farthest->first)].name);
        map.insert(u"farthestDistance"_s, distanceText(s.farthest->second));
    }
    return map;
}

QString GlobeModel::statsText() const
{
    if (!m_history)
        return {};
    const auto s = m_history->stats(m_year > 0 ? std::optional<int>(m_year) : std::nullopt);
    QStringList parts;
    if (s.countries > 0)
        parts.append(QCoreApplication::translate("GlobeModel", "%n countries", "", s.countries));
    parts.append(QCoreApplication::translate("GlobeModel", "%n places", "", s.places));
    if (s.trips > 0)
        parts.append(QCoreApplication::translate("GlobeModel", "%n trips", "", s.trips));
    if (s.distance > 0)
        parts.append(distanceText(s.distance));
    return parts.join(u" · "_s);
}

QVariantMap GlobeModel::home() const
{
    if (!m_history || !m_history->home())
        return {};
    const auto &place = m_history->places()[size_t(*m_history->home())];
    return {{u"name"_s, place.name}, {u"latitude"_s, place.coordinate.latitude}, {u"longitude"_s, place.coordinate.longitude}};
}

int GlobeModel::placesWithoutCountry() const
{
    return m_history ? int(m_history->placesWithoutCountry().size()) : 0;
}

void GlobeModel::rebuild()
{
    m_trips.clear();
    m_places.clear();
    m_legs.clear();
    m_continents.clear();
    m_countryCount = 0;
    if (!m_history || !m_session) {
        Q_EMIT changed();
        return;
    }
    const auto year = m_year > 0 ? std::optional<int>(m_year) : std::nullopt;
    const auto &allPlaces = m_history->places();
    QList<qint64> coverIds;
    const auto trips = m_history->trips(year);
    const auto places = m_history->places(year);
    for (const auto &trip : trips)
        coverIds.append(trip.cover);
    for (const auto &place : places)
        coverIds.append(place.cover);
    QHash<qint64, MediaItem> covers;
    for (const auto &item : m_session->store().items(coverIds))
        covers.insert(item.fileId, item);
    auto coverUrl = [&](qint64 id) {
        const auto item = covers.value(id);
        return item.fileId ? previewUrl(item.fileId, item.etag, 256, item.mimeType, {}, item.hasPreview) : QString();
    };

    for (auto it = trips.rbegin(); it != trips.rend(); ++it) {
        const auto &trip = *it;
        QString title = trip.placeNames.mid(0, 2).join(u" & "_s);
        if (title.isEmpty())
            title = QCoreApplication::translate("GlobeModel", "Trip");
        // The middle of the trip's visits, to turn the globe to.
        domain::GeoCentroid centroid;
        for (const int visit : trip.visits)
            centroid.add(m_history->visits()[size_t(visit)].coordinate);
        const auto middle = centroid.value().value_or(domain::GeoCoordinate{0, 0});
        m_trips.append(QVariantMap{{u"id"_s, trip.id},
                                   {u"title"_s, title},
                                   {u"dates"_s, dateRange(trip.start, trip.end)},
                                   {u"distance"_s, distanceText(trip.distance)},
                                   {u"count"_s, trip.itemCount},
                                   {u"cover"_s, coverUrl(trip.cover)},
                                   {u"latitude"_s, middle.latitude},
                                   {u"longitude"_s, middle.longitude}});
    }
    for (const auto &place : places) {
        m_places.append(QVariantMap{{u"id"_s, place.id},
                                    {u"name"_s, place.name.isEmpty() ? QCoreApplication::translate("GlobeModel", "Unnamed place") : place.name},
                                    {u"latitude"_s, place.coordinate.latitude},
                                    {u"longitude"_s, place.coordinate.longitude},
                                    {u"count"_s, place.itemCount},
                                    {u"isHome"_s, m_history->home() == place.id},
                                    {u"cover"_s, coverUrl(place.cover)}});
    }
    for (const auto &leg : m_history->legs(year)) {
        const auto &a = allPlaces[size_t(leg.from)].coordinate;
        const auto &b = allPlaces[size_t(leg.to)].coordinate;
        QVariantList path;
        for (const auto &point : greatCircle(a, b, 32))
            path.append(QVariant::fromValue(QVariantList{point.latitude, point.longitude}));
        m_legs.append(QVariantMap{{u"from"_s, QVariantList{a.latitude, a.longitude}},
                                  {u"to"_s, QVariantList{b.latitude, b.longitude}},
                                  {u"count"_s, leg.count},
                                  {u"latest"_s, leg.latest},
                                  {u"path"_s, path}});
    }
    // Countries per continent, continents by how many countries were visited there.
    QMap<QString, QVariantList> byContinent;
    const auto countries = m_history->countries(year);
    m_countryCount = int(countries.size());
    for (const auto &country : countries) {
        QVariantList yearList;
        for (const int y : country.years)
            yearList.append(y);
        const auto territory = QLocale::codeToTerritory(country.code);
        byContinent[continent(country.code)].append(QVariantMap{
            {u"code"_s, country.code},
            {u"flag"_s, domain::GlobeTravel::flag(country.code)},
            {u"name"_s, territory == QLocale::AnyTerritory ? country.code : QLocale::territoryToString(territory)},
            {u"years"_s, yearList},
            {u"count"_s, country.itemCount}});
    }
    QList<QString> names = byContinent.keys();
    std::sort(names.begin(), names.end(), [&](const QString &a, const QString &b) {
        return byContinent[a].size() != byContinent[b].size() ? byContinent[a].size() > byContinent[b].size() : a < b;
    });
    for (const auto &name : names)
        m_continents.append(QVariantMap{{u"continent"_s, name}, {u"countries"_s, byContinent[name]}});
    Q_EMIT changed();
    renderTexture();
}

QString GlobeModel::placeItems(int place) const
{
    return m_history ? itemList(m_history->itemsOfPlace(place, m_year > 0 ? std::optional<int>(m_year) : std::nullopt)) : QString();
}

QString GlobeModel::tripItems(int trip) const
{
    if (!m_history || trip < 0 || size_t(trip) >= m_history->trips().size())
        return {};
    return itemList(m_history->itemsOfTrip(m_history->trips()[size_t(trip)]));
}

QString GlobeModel::countryItems(const QString &code) const
{
    return m_history ? itemList(m_history->itemsInCountry(code, m_year > 0 ? std::optional<int>(m_year) : std::nullopt)) : QString();
}

// MARK: - Texture

void GlobeModel::loadBaseMap()
{
    if (m_baseMapRequested)
        return;
    m_baseMapRequested = true;
    const QString tileTemplate = MapSettings().tileUrl();
    const QString folder = cacheFolder() + u'/' +
                           QString::fromLatin1(QCryptographicHash::hash(tileTemplate.toUtf8(), QCryptographicHash::Sha1).toHex().left(12));
    QDir().mkpath(folder);
    const int count = 1 << tileZoom;
    auto mosaic = std::make_shared<QImage>(QSize(count * tileSize, count * tileSize), QImage::Format_RGB32);
    mosaic->fill(QColor(u"#aad3df"_s)); // OSM's water colour where a tile is missing
    auto remaining = std::make_shared<int>(count * count);
    auto failures = std::make_shared<int>(0);
    QPointer<GlobeModel> self(this);
    auto done = [self, mosaic, failures]() {
        if (!self)
            return;
        const bool usable = *failures < 16;
        QtConcurrent::run([mosaic, usable] { return usable ? equirectangular(*mosaic, textureSize) : plainBase(); })
            .then(self, [self](const QImage &base) {
                self->m_baseMap = base;
                self->renderTexture();
            });
    };
    for (int x = 0; x < count; ++x) {
        for (int y = 0; y < count; ++y) {
            const QString file = folder + u"/%1-%2-%3.png"_s.arg(tileZoom).arg(x).arg(y);
            auto place = [mosaic, x, y](const QImage &tile) {
                QPainter painter(mosaic.get());
                painter.drawImage(QRect(x * tileSize, y * tileSize, tileSize, tileSize), tile);
            };
            if (QFile::exists(file)) {
                place(QImage(file));
                if (--*remaining == 0)
                    done();
                continue;
            }
            QString url = tileTemplate;
            url.replace(u"{z}"_s, QString::number(tileZoom)).replace(u"{x}"_s, QString::number(x)).replace(u"{y}"_s, QString::number(y));
            QNetworkRequest request{QUrl(url)};
            request.setHeader(QNetworkRequest::UserAgentHeader, MapSettings::userAgent()); // OSM tile usage policy
            auto *reply = m_network->get(request);
            connect(reply, &QNetworkReply::finished, this, [reply, file, place, remaining, failures, done] {
                reply->deleteLater();
                const QByteArray data = reply->readAll();
                QImage tile;
                if (reply->error() == QNetworkReply::NoError && tile.loadFromData(data)) {
                    QFile out(file);
                    if (out.open(QIODevice::WriteOnly))
                        out.write(data);
                    place(tile);
                } else {
                    ++*failures;
                }
                if (--*remaining == 0)
                    done();
            });
        }
    }
}

void GlobeModel::renderTexture()
{
    if (!m_history)
        return;
    const QImage base = m_baseMap.isNull() ? plainBase() : m_baseMap;
    struct Leg
    {
        QList<domain::GeoCoordinate> path;
        int count;
        double recency;
    };
    QList<Leg> legs;
    double newest = 0, oldest = 0;
    for (const auto &value : std::as_const(m_legs)) {
        const auto leg = value.toMap();
        const double latest = leg.value(u"latest"_s).toDouble();
        newest = newest == 0 ? latest : std::max(newest, latest);
        oldest = oldest == 0 ? latest : std::min(oldest, latest);
    }
    for (const auto &value : std::as_const(m_legs)) {
        const auto leg = value.toMap();
        Leg entry;
        for (const auto &point : leg.value(u"path"_s).toList()) {
            const auto pair = point.toList();
            entry.path.append({pair.value(0).toDouble(), pair.value(1).toDouble()});
        }
        entry.count = leg.value(u"count"_s).toInt();
        entry.recency = newest > oldest ? (leg.value(u"latest"_s).toDouble() - oldest) / (newest - oldest) : 1;
        legs.append(entry);
    }
    struct Dot
    {
        domain::GeoCoordinate coordinate;
        int count;
        bool home;
    };
    QList<Dot> dots;
    for (const auto &value : std::as_const(m_places)) {
        const auto place = value.toMap();
        dots.append({{place.value(u"latitude"_s).toDouble(), place.value(u"longitude"_s).toDouble()}, place.value(u"count"_s).toInt(),
                     place.value(u"isHome"_s).toBool()});
    }
    const quint64 generation = ++m_textureGeneration;
    const QString folder = cacheFolder();
    QtConcurrent::run([base, legs, dots, folder, generation] {
        QImage image = base.convertToFormat(QImage::Format_RGB32);
        QPainter painter(&image);
        painter.setRenderHint(QPainter::Antialiasing);
        // Slightly darker, so the routes stand out.
        painter.fillRect(image.rect(), QColor(0, 20, 40, 60));
        for (const auto &leg : legs) {
            const QColor color = QColor::fromHsvF(0.08f, 0.85f, float(0.55 + 0.45 * leg.recency));
            painter.setPen(QPen(color, 1.5 + std::min(4.0, leg.count * 0.8), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            QPainterPath path;
            for (int i = 0; i < leg.path.size(); ++i) {
                const QPointF p = pixel(leg.path[i], image.size());
                // A jump across the antimeridian starts a new part of the line.
                if (i == 0 || std::abs(leg.path[i].longitude - leg.path[i - 1].longitude) > 180)
                    path.moveTo(p);
                else
                    path.lineTo(p);
            }
            painter.drawPath(path);
        }
        for (const auto &dot : dots) {
            const QPointF p = pixel(dot.coordinate, image.size());
            const double r = 4 + std::min(8.0, std::sqrt(double(dot.count)));
            painter.setPen(QPen(Qt::white, 2));
            painter.setBrush(dot.home ? QColor(u"#0082c9"_s) : QColor(u"#ff7a1a"_s));
            painter.drawEllipse(p, r, r);
            if (dot.home) {
                painter.setBrush(Qt::NoBrush);
                painter.setPen(QPen(Qt::white, 3));
                painter.drawEllipse(p, r + 6, r + 6);
            }
        }
        painter.end();
        QDir().mkpath(folder);
        // A new file name per rendering, so Qt Quick 3D loads it again; older ones are removed.
        for (const auto &old : QDir(folder).entryList({u"globe-*.jpg"_s}, QDir::Files))
            QFile::remove(QDir(folder).filePath(old));
        const QString file = folder + u"/globe-%1.jpg"_s.arg(generation);
        return image.save(file, "JPG", 90) ? file : QString();
    }).then(this, [this, generation](const QString &file) {
        if (generation != m_textureGeneration || file.isEmpty())
            return;
        m_textureSource = QUrl::fromLocalFile(file).toString();
        Q_EMIT textureChanged();
    });
}

// MARK: - Countries from OpenStreetMap

void GlobeModel::lookUpCountries()
{
    if (!m_history || lookingUp())
        return;
    QSettings().setValue(u"globe/lookupAllowed"_s, true);
    int count = 0;
    for (const auto &place : m_history->placesWithoutCountry()) {
        if (count++ >= maximumLookups)
            break;
        m_lookups.push_back({place.id, place.coordinate});
    }
    Q_EMIT lookupChanged();
    lookUpNext();
}

void GlobeModel::lookUpNext()
{
    if (m_lookups.empty()) {
        Q_EMIT lookupChanged();
        if (m_history) {
            m_history = std::make_shared<domain::GlobeTravel>(m_history->assigningCountries(cachedCountries(*m_history)));
            rebuild();
        }
        return;
    }
    const Lookup next = m_lookups.front();
    m_lookups.pop_front();
    QSettings settings;
    if (settings.contains(countryCacheKey(next.coordinate))) {
        lookUpNext();
        return;
    }
    QUrl url(u"https://nominatim.openstreetmap.org/reverse"_s);
    QUrlQuery query;
    query.addQueryItem(u"format"_s, u"jsonv2"_s);
    query.addQueryItem(u"zoom"_s, u"3"_s);
    query.addQueryItem(u"lat"_s, QString::number(next.coordinate.latitude, 'f', 2));
    query.addQueryItem(u"lon"_s, QString::number(next.coordinate.longitude, 'f', 2));
    url.setQuery(query);
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader, MapSettings::userAgent());
    auto *reply = m_network->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, next] {
        reply->deleteLater();
        if (reply->error() == QNetworkReply::NoError) {
            const auto json = QJsonDocument::fromJson(reply->readAll()).object();
            const QString code = json.value(u"address"_s).toObject().value(u"country_code"_s).toString().toUpper();
            if (code.size() == 2)
                QSettings().setValue(countryCacheKey(next.coordinate), code);
        } else {
            qCInfo(lcGlobe) << "country lookup failed:" << reply->errorString();
        }
        m_lookupTimer.start();
    });
}

} // namespace ncp::ui
