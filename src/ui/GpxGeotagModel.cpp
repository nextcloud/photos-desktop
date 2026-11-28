// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "GpxGeotagModel.h"

#include "domain/MetadataEdit.h"
#include "store/Outbox.h"

#include <QFile>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QUrl>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>

Q_LOGGING_CATEGORY(lcGpx, "ncp.ui.gpx")

using namespace Qt::StringLiterals;
using ncp::domain::GpxTagger::Match;
using ncp::domain::GpxTrack;

namespace ncp::ui {

/// Photos taken this long before the track's first or after its last point are looked at library-wide.
static constexpr double libraryMargin = 14 * 3600;

GpxGeotagModel::GpxGeotagModel(QObject *parent)
    : QObject(parent)
{
}

void GpxGeotagModel::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    if (m_session)
        disconnect(m_session, nullptr, this, nullptr);
    m_session = session;
    if (m_session)
        connect(m_session, &core::Session::featuresChanged, this, &GpxGeotagModel::sessionChanged);
    m_undo.clear();
    Q_EMIT sessionChanged();
    Q_EMIT undoChanged();
    reloadPhotos();
}

bool GpxGeotagModel::available() const
{
    return m_session && m_session->features().has(ServerFeature::MetadataEdit);
}

void GpxGeotagModel::setFileIds(const QVariantList &ids)
{
    m_fileIds = ids;
    Q_EMIT scopeChanged();
    reloadPhotos();
}

void GpxGeotagModel::setOffsetMinutes(int minutes)
{
    minutes = std::clamp(minutes, -14 * 60, 14 * 60);
    if (minutes == m_offsetMinutes)
        return;
    m_offsetMinutes = minutes;
    Q_EMIT settingsChanged();
    rematch();
}

void GpxGeotagModel::setToleranceMinutes(int minutes)
{
    minutes = std::clamp(minutes, 1, 60);
    if (minutes == m_toleranceMinutes)
        return;
    m_toleranceMinutes = minutes;
    Q_EMIT settingsChanged();
    rematch();
}

void GpxGeotagModel::setMaxGapMinutes(int minutes)
{
    minutes = std::clamp(minutes, 1, 240);
    if (minutes == m_maxGapMinutes)
        return;
    m_maxGapMinutes = minutes;
    Q_EMIT settingsChanged();
    rematch();
}

void GpxGeotagModel::setOnlyWithoutLocation(bool value)
{
    if (value == m_onlyWithoutLocation)
        return;
    m_onlyWithoutLocation = value;
    Q_EMIT settingsChanged();
    rematch();
}

void GpxGeotagModel::load(const QVariantList &pathsOrUrls)
{
    QStringList paths;
    for (const auto &value : pathsOrUrls) {
        const QUrl url = value.toUrl();
        const QString path = url.isLocalFile() ? url.toLocalFile() : value.toString();
        if (!path.isEmpty())
            paths.append(path);
    }
    if (paths.isEmpty())
        return;
    m_loading = true;
    m_error.clear();
    Q_EMIT trackChanged();
    struct Loaded
    {
        QList<GpxTrack> tracks;
        QStringList names;
        QStringList errors;
    };
    QtConcurrent::run([paths] {
        Loaded loaded;
        for (const auto &path : paths) {
            QFile file(path);
            if (!file.open(QIODevice::ReadOnly) || file.size() > (256 << 20)) {
                loaded.errors.append(QFileInfo(path).fileName());
                continue;
            }
            GpxTrack::Error error = GpxTrack::Error::None;
            auto track = GpxTrack::parse(file.readAll(), &error);
            if (track.isEmpty()) {
                loaded.errors.append(QFileInfo(path).fileName());
                continue;
            }
            loaded.tracks.append(std::move(track));
            loaded.names.append(QFileInfo(path).fileName());
        }
        return loaded;
    }).then(this, [this](const Loaded &loaded) {
        m_loading = false;
        if (!loaded.errors.isEmpty())
            m_error = tr("No track with times in %1.").arg(loaded.errors.join(u", "_s));
        if (!loaded.tracks.isEmpty()) {
            m_track = GpxTrack::merged(QList<GpxTrack>{m_track} + loaded.tracks);
            m_files += loaded.names;
            // A path for the map: at most about 2 000 points.
            m_path.clear();
            const qsizetype step = std::max<qsizetype>(1, m_track.points.size() / 2000);
            double minLat = 90, minLon = 180, maxLat = -90, maxLon = -180;
            for (qsizetype i = 0; i < m_track.points.size(); ++i) {
                const auto &p = m_track.points[i];
                minLat = std::min(minLat, p.latitude);
                maxLat = std::max(maxLat, p.latitude);
                minLon = std::min(minLon, p.longitude);
                maxLon = std::max(maxLon, p.longitude);
                if (i % step == 0 || i == m_track.points.size() - 1)
                    m_path.append(QVariant(QVariantList{p.latitude, p.longitude}));
            }
            m_bounds = {minLat, minLon, maxLat, maxLon};
        }
        Q_EMIT trackChanged();
        reloadPhotos();
    });
}

void GpxGeotagModel::clear()
{
    m_track = {};
    m_files.clear();
    m_path.clear();
    m_bounds.clear();
    m_error.clear();
    Q_EMIT trackChanged();
    reloadPhotos();
}

void GpxGeotagModel::reloadPhotos()
{
    m_photos.clear();
    if (m_session && !m_track.isEmpty()) {
        try {
            auto &store = m_session->store();
            QList<FileId> ids;
            if (!m_fileIds.isEmpty()) {
                for (const auto &id : m_fileIds)
                    ids.append(id.toLongLong());
            } else {
                auto s = store.db().prepare(u"SELECT fileId FROM media WHERE mountType = '' AND isArchived = 0 AND isLivePhotoVideo = 0 "
                                            u"AND coalesce(capturedAt, modifiedAt) BETWEEN ? AND ?"_s);
                s.bindAll({m_track.start() - libraryMargin, m_track.end() + libraryMargin});
                while (s.step())
                    ids.append(s.int64(0));
            }
            for (auto &item : store.items(ids)) {
                if (item.isOwnStorage() && item.permissions.canWrite() && !item.isLivePhotoVideo)
                    m_photos.push_back(std::move(item));
            }
            std::sort(m_photos.begin(), m_photos.end(), [](const MediaItem &a, const MediaItem &b) { return a.timestamp() < b.timestamp(); });
        } catch (const store::SqlError &error) {
            qCWarning(lcGpx) << error.message();
        }
    }
    rematch();
}

QList<domain::GpxTagger::Photo> GpxGeotagModel::taggerPhotos(bool all) const
{
    QList<domain::GpxTagger::Photo> photos;
    for (const auto &item : m_photos) {
        if (!all && m_onlyWithoutLocation && item.hasLocation())
            continue;
        photos.append({item.fileId, item.timestamp(), item.latitude, item.longitude});
    }
    return photos;
}

void GpxGeotagModel::rematch()
{
    const auto photos = taggerPhotos(false);
    m_candidateCount = int(photos.size());
    m_found = domain::GpxTagger::match(photos, m_track, m_offsetMinutes * 60.0, m_toleranceMinutes * 60.0, m_maxGapMinutes * 60.0);
    QHash<FileId, const MediaItem *> byId;
    for (const auto &item : m_photos)
        byId.insert(item.fileId, &item);
    m_matches.clear();
    for (const auto &match : m_found) {
        const MediaItem *item = byId.value(match.fileId);
        if (!item)
            continue;
        m_matches.append(QVariantMap{{u"fileId"_s, match.fileId},
                                     {u"name"_s, item->name},
                                     {u"etag"_s, item->etag},
                                     {u"time"_s, item->timestamp()},
                                     {u"latitude"_s, match.latitude},
                                     {u"longitude"_s, match.longitude},
                                     {u"minutes"_s, match.distance / 60.0},
                                     {u"interpolated"_s, match.interpolated},
                                     {u"hadLocation"_s, item->hasLocation()}});
    }
    Q_EMIT matchesChanged();
}

bool GpxGeotagModel::suggestOffset()
{
    const auto offset = domain::GpxTagger::suggestedOffset(taggerPhotos(true), m_track, m_toleranceMinutes * 60.0);
    if (!offset)
        return false;
    setOffsetMinutes(int(*offset / 60));
    return true;
}

int GpxGeotagModel::apply()
{
    if (!available() || m_found.isEmpty())
        return 0;
    QHash<FileId, const MediaItem *> byId;
    for (const auto &item : m_photos)
        byId.insert(item.fileId, &item);
    QList<Previous> previous;
    try {
        for (const auto &match : m_found) {
            const MediaItem *item = byId.value(match.fileId);
            if (!item || !domain::MetadataEdit::isValidPosition(match.latitude, match.longitude))
                continue;
            // core-finish's metadata operation (PROPPATCH of nc:metadata-photos-gps on Nextcloud 35+).
            store::PendingOperation op;
            op.kind = store::PendingOperation::Kind::Metadata;
            op.fileId = item->fileId;
            op.path = item->path;
            op.etag = item->etag;
            op.payload = {{u"latitude"_s, match.latitude}, {u"longitude"_s, match.longitude}};
            store::OutboxQueue::enqueue(m_session->store(), op);
            previous.append({item->fileId, item->latitude, item->longitude});
        }
    } catch (const store::SqlError &error) {
        Q_EMIT changed(error.message());
    }
    if (previous.isEmpty())
        return 0;
    m_undo = previous;
    Q_EMIT undoChanged();
    Q_EMIT m_session->outboxRunRequested();
    Q_EMIT changed(tr("Placed %n item(s) on the track.", nullptr, int(previous.size())));
    reloadPhotos();
    return int(previous.size());
}

void GpxGeotagModel::undo()
{
    if (!m_session || m_undo.isEmpty())
        return;
    const auto undo = m_undo;
    m_undo.clear();
    Q_EMIT undoChanged();
    try {
        for (const auto &entry : undo) {
            const auto item = m_session->store().item(entry.fileId);
            if (!item)
                continue;
            store::PendingOperation op;
            op.kind = store::PendingOperation::Kind::Metadata;
            op.fileId = item->fileId;
            op.path = item->path;
            op.etag = item->etag;
            if (entry.latitude && entry.longitude)
                op.payload = {{u"latitude"_s, *entry.latitude}, {u"longitude"_s, *entry.longitude}};
            else
                op.payload = {{u"removeLocation"_s, true}};
            store::OutboxQueue::enqueue(m_session->store(), op);
        }
    } catch (const store::SqlError &error) {
        Q_EMIT changed(error.message());
        return;
    }
    Q_EMIT m_session->outboxRunRequested();
    Q_EMIT changed(tr("Undone."));
    reloadPhotos();
}

} // namespace ncp::ui
