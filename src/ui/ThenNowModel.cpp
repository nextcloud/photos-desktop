// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Queries ported from photos-apple: PhotosStore/Queries/TravelQueries.swift.

#include "ThenNowModel.h"

#include "CollageImageLoader.h"
#include "FilmController.h"
#include "FilmExporter.h"
#include "media/ThenNowVideo.h"
#include "Models.h"
#include "store/AccountStore.h"

#include <QCoreApplication>
#include <QLoggingCategory>
#include <QtConcurrent/QtConcurrentRun>

#include <cmath>
#include <numbers>

Q_LOGGING_CATEGORY(lcThenNow, "ncp.thennow")

using namespace Qt::StringLiterals;

namespace ncp::ui {

namespace {

constexpr int signatureSide = 16;

QString fallbackTitle()
{
    return QCoreApplication::translate("ThenNowModel", "This place", "Then and now: a spot without a place name");
}

struct Computed
{
    std::vector<domain::ThenNowSpot> spots;
    QHash<qint64, MediaItem> covers;
};

/// The box of the index around a coordinate (a little larger than `radius`), as in TravelQueries.swift.
QString nearCondition(const domain::GeoCoordinate &center, double radius, QList<store::SqlValue> &args)
{
    const double latitudeReach = radius / 111'195;
    const double scale = std::max(std::cos(std::min(89.9, std::abs(center.latitude) + latitudeReach) * std::numbers::pi / 180), 1e-3);
    const double longitudeReach = std::min(180.0, latitudeReach / scale);
    args << std::max(-90.0, center.latitude - latitudeReach) << std::min(90.0, center.latitude + latitudeReach);
    const double west = center.longitude - longitudeReach;
    const double east = center.longitude + longitudeReach;
    QString longitudes;
    if (longitudeReach >= 180) {
        longitudes = u"1"_s;
    } else if (west < -180) {
        longitudes = u"(longitude >= ? OR longitude <= ?)"_s;
        args << west + 360 << east;
    } else if (east > 180) {
        longitudes = u"(longitude >= ? OR longitude <= ?)"_s;
        args << west << east - 360;
    } else {
        longitudes = u"(longitude >= ? AND longitude <= ?)"_s;
        args << west << east;
    }
    return u"latitude >= ? AND latitude <= ? AND "_s + longitudes;
}

const QString locatedSql = u"SELECT fileId, timestamp, latitude, longitude, place, placeCountry, isFavorite FROM media "
                           u"WHERE isLivePhotoVideo = 0 AND isArchived = 0 AND latitude IS NOT NULL AND longitude IS NOT NULL"_s;

std::vector<domain::LocatedItem> fetchLocated(store::AccountStore &store, const QString &sql, const QList<store::SqlValue> &args)
{
    std::vector<domain::LocatedItem> result;
    auto statement = store.db().prepare(sql);
    statement.bindAll(args);
    while (statement.step()) {
        auto item = domain::LocatedItem::make(statement.int64(0), statement.real(1), statement.real(2), statement.real(3),
                                              statement.text(4), statement.text(5), statement.boolean(6));
        if (item.coordinate.isValid())
            result.push_back(item);
    }
    return result;
}

} // namespace

std::vector<domain::LocatedItem> ThenNowModel::readLocated(store::AccountStore &store)
{
    return fetchLocated(store, locatedSql, {});
}

QList<float> ThenNowModel::signature(const QImage &image)
{
    if (image.isNull())
        return {};
    const QImage small = image.convertToFormat(QImage::Format_Grayscale8)
                             .scaled(signatureSide, signatureSide, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    QList<float> values;
    values.reserve(signatureSide * signatureSide);
    double sum = 0;
    for (int y = 0; y < small.height(); ++y) {
        const uchar *line = small.constScanLine(y);
        for (int x = 0; x < small.width(); ++x) {
            values.append(line[x]);
            sum += line[x];
        }
    }
    // Normalised for brightness and contrast, so the same view at another hour or season still matches.
    const double mean = sum / values.size();
    double variance = 0;
    for (const float value : values)
        variance += (value - mean) * (value - mean);
    const double deviation = std::sqrt(variance / values.size());
    for (auto &value : values)
        value = float(deviation > 1e-6 ? (value - mean) / deviation : 0);
    return values;
}

std::optional<double> ThenNowModel::signatureDistance(const QList<float> &a, const QList<float> &b)
{
    if (a.isEmpty() || a.size() != b.size())
        return std::nullopt;
    double total = 0;
    for (qsizetype i = 0; i < a.size(); ++i)
        total += (a[i] - b[i]) * (a[i] - b[i]);
    return std::sqrt(total / a.size());
}

ThenNowModel::ThenNowModel(QObject *parent)
    : QObject(parent)
{
}

void ThenNowModel::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    m_session = session;
    Q_EMIT sessionChanged();
    reload();
}

void ThenNowModel::setReduceMotion(bool value)
{
    if (value == m_reduceMotion)
        return;
    m_reduceMotion = value;
    Q_EMIT currentChanged();
}

void ThenNowModel::reload()
{
    if (!m_session || m_loading)
        return;
    m_loading = true;
    Q_EMIT spotsChanged();
    const QString path = m_session->databasePath();
    QtConcurrent::run([path] {
        Computed computed;
        try {
            store::AccountStore store(path, store::Database::Mode::ReadOnly);
            computed.spots = domain::ThenNow::spots(readLocated(store));
            QList<qint64> covers;
            for (const auto &spot : computed.spots) {
                covers.append(spot.years.first().cover());
                covers.append(spot.years.last().cover());
            }
            for (const auto &item : store.items(covers))
                computed.covers.insert(item.fileId, item);
        } catch (const store::SqlError &error) {
            qCWarning(lcThenNow) << error.message();
        }
        return computed;
    }).then(this, [this](const Computed &computed) {
        m_loading = false;
        m_spots = computed.spots;
        m_spotList.clear();
        auto cover = [&](const domain::ThenNowSpot::Year &year) {
            const auto item = computed.covers.value(year.cover());
            return QVariantMap{{u"year"_s, year.year},
                               {u"fileId"_s, year.cover()},
                               {u"preview"_s, previewUrl(item.fileId, item.etag, 512, item.mimeType, {}, item.hasPreview)}};
        };
        for (const auto &spot : m_spots) {
            m_spotList.append(QVariantMap{{u"id"_s, spot.id},
                                          {u"title"_s, domain::ThenNow::title(spot, fallbackTitle())},
                                          {u"place"_s, spot.placeName.isEmpty() ? fallbackTitle() : spot.placeName},
                                          {u"count"_s, spot.itemCount()},
                                          {u"yearCount"_s, int(spot.years.size())},
                                          {u"first"_s, cover(spot.years.first())},
                                          {u"last"_s, cover(spot.years.last())}});
        }
        Q_EMIT spotsChanged();
    });
}

QVariantMap ThenNowModel::yearMap(const domain::ThenNowSpot::Year &year) const
{
    QVariantMap map{{u"year"_s, year.year}, {u"cover"_s, year.cover()}, {u"count"_s, int(year.items.size())}};
    QStringList ids;
    for (const auto id : year.items)
        ids.append(QString::number(id));
    map.insert(u"items"_s, ids.join(u','));
    if (m_session) {
        if (const auto item = m_session->store().anyItem(year.cover())) {
            const QString edit = m_session->pipeline()->renditionTag(item->fileId);
            map.insert(u"preview"_s, previewUrl(item->fileId, item->etag, 512, item->mimeType, {}, item->hasPreview, edit));
            map.insert(u"previewLarge"_s, previewUrl(item->fileId, item->etag, 1024, item->mimeType, {}, item->hasPreview, edit));
        }
    }
    return map;
}

QVariantMap ThenNowModel::current() const
{
    if (!m_current)
        return {};
    QVariantList years;
    for (const auto &year : m_current->years)
        years.append(yearMap(year));
    return {{u"id"_s, m_current->id},
            {u"title"_s, domain::ThenNow::title(*m_current, fallbackTitle())},
            {u"place"_s, m_current->placeName.isEmpty() ? fallbackTitle() : m_current->placeName},
            {u"count"_s, m_current->itemCount()},
            {u"years"_s, years}};
}

double ThenNowModel::duration() const
{
    return m_current ? domain::TimeLapsePlan::player(int(m_current->years.size()), m_reduceMotion).duration() : 0;
}

QVariantMap ThenNowModel::moment(double seconds) const
{
    const auto plan = domain::TimeLapsePlan::player(m_current ? int(m_current->years.size()) : 0, m_reduceMotion);
    const auto m = plan.moment(seconds);
    return {{u"from"_s, m.from}, {u"to"_s, m.to},           {u"mix"_s, m.mix},
            {u"fromScale"_s, m.fromScale}, {u"toScale"_s, m.toScale}, {u"captioned"_s, m.captioned()}};
}

QString ThenNowModel::allItems() const
{
    QStringList ids;
    if (m_current) {
        for (const auto id : m_current->allItems())
            ids.append(QString::number(id));
    }
    return ids.join(u',');
}

void ThenNowModel::open(int index)
{
    if (index < 0 || size_t(index) >= m_spots.size())
        return;
    setCurrent(m_spots[size_t(index)], std::nullopt);
}

bool ThenNowModel::hasSpotAround(qint64 fileId)
{
    if (!m_session)
        return false;
    const auto item = m_session->store().item(fileId);
    if (!item || !item->latitude || !item->longitude)
        return false;
    const domain::LocatedItem located = domain::LocatedItem::make(item->fileId, item->timestamp(), *item->latitude, *item->longitude);
    QList<store::SqlValue> args;
    const QString condition = nearCondition(located.coordinate, domain::ThenNow::radius, args);
    const auto nearby = fetchLocated(m_session->store(), locatedSql + u" AND "_s + condition, args);
    return domain::ThenNow::spotAround(located, nearby).has_value();
}

bool ThenNowModel::openAround(qint64 fileId)
{
    if (!m_session)
        return false;
    const auto item = m_session->store().item(fileId);
    if (!item || !item->latitude || !item->longitude)
        return false;
    const auto located = domain::LocatedItem::make(item->fileId, item->timestamp(), *item->latitude, *item->longitude, item->place,
                                                   item->placeCountry, item->isFavorite);
    QList<store::SqlValue> args;
    const QString condition = nearCondition(located.coordinate, domain::ThenNow::radius, args);
    const auto spot = domain::ThenNow::spotAround(located, fetchLocated(m_session->store(), locatedSql + u" AND "_s + condition, args));
    if (!spot)
        return false;
    setCurrent(spot, QDateTime::fromSecsSinceEpoch(qint64(item->timestamp())).date().year());
    return true;
}

void ThenNowModel::close()
{
    setCurrent(std::nullopt, std::nullopt);
}

void ThenNowModel::setCurrent(const std::optional<domain::ThenNowSpot> &spot, std::optional<int> anchorYear)
{
    ++m_generation;
    m_current = spot;
    m_aligning = false;
    Q_EMIT currentChanged();
    if (m_current)
        align(anchorYear);
}

void ThenNowModel::align(std::optional<int> anchorYear)
{
    if (!m_session || !m_current)
        return;
    // The photos compared: up to 4 of the anchor year, up to 12 of each other year (6 with more than 8 years).
    const auto spot = *m_current;
    const int wanted = anchorYear.value_or(spot.years.last().year);
    const int perYear = spot.years.size() > 8 ? 6 : domain::ThenNow::comparedPerYear;
    QList<qint64> ids;
    for (const auto &year : spot.years)
        ids += year.year == wanted ? year.items.mid(0, 4) : domain::ThenNow::compared(year, perYear);
    if (ids.size() <= int(spot.years.size()))
        return; // one photo per year: nothing to choose
    m_aligning = true;
    Q_EMIT currentChanged();
    const quint64 generation = m_generation;
    QPointer<ThenNowModel> self(this);
    CollageImageLoader::load(m_session, ids, 256, [self, generation, spot, anchorYear](const QHash<qint64, QImage> &images) {
        if (!self || generation != self->m_generation)
            return;
        QtConcurrent::run([images, spot, anchorYear] {
            QHash<qint64, QList<float>> signatures;
            for (auto it = images.cbegin(); it != images.cend(); ++it)
                signatures.insert(it.key(), signature(it.value()));
            return domain::ThenNow::alignedYears(spot, anchorYear, 4, [&](qint64 a, qint64 b) {
                return signatureDistance(signatures.value(a), signatures.value(b));
            });
        }).then(self, [self, generation](const domain::ThenNowSpot &aligned) {
            if (generation != self->m_generation)
                return;
            self->m_current = aligned;
            self->m_aligning = false;
            Q_EMIT self->currentChanged();
        });
    });
}

// MARK: create-finish — the time-lapse as a video

void ThenNowModel::exportVideo(FilmExporter *exporter, const QString &path)
{
    if (!exporter || exporter->running() || !m_current || !m_session || m_current->years.size() < 2)
        return;
    const auto spot = *m_current;
    const QString title = domain::ThenNow::title(spot, fallbackTitle());
    QPointer<FilmExporter> target(exporter);
    QList<qint64> ids;
    for (const auto &year : spot.years)
        ids.append(year.cover());
    CollageImageLoader::load(m_session, ids, 2048, [target, spot, title, path](const QHash<qint64, QImage> &images) {
        if (!target || target->running())
            return;
        std::vector<media::ThenNowVideo::Frame> frames;
        std::vector<QImage> pictures;
        for (const auto &year : spot.years) {
            const QImage image = images.value(year.cover());
            frames.push_back({image, QString::number(year.year)});
            if (!image.isNull())
                pictures.push_back(image);
        }
        const QSize size = media::ThenNowVideo::size(pictures, target->resolution());
        auto video = std::make_shared<media::ThenNowVideo>(std::move(frames), size, media::ThenNowVideo::plan(int(spot.years.size())));
        qCInfo(lcThenNow) << "exporting the time-lapse of" << title << "at" << size << video->duration() << "s";
        target->startFrames(title, video->duration(), size, [video](double time) { return video->render(time); }, path);
    });
}

} // namespace ncp::ui
