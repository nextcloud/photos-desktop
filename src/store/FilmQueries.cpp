// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "FilmQueries.h"

#include "domain/FilmThroughYears.h"
#include "domain/FilmTravel.h"

#include <QJsonArray>
#include <QJsonDocument>

using namespace Qt::StringLiterals;
using namespace ncp::domain;

namespace ncp::store::FilmQueries {

std::optional<FilmCrop> boxFromJson(const QString &json)
{
    const auto array = QJsonDocument::fromJson(json.toUtf8()).array();
    if (array.size() != 4)
        return std::nullopt;
    return FilmCrop{array[0].toDouble(), array[1].toDouble(), array[2].toDouble(), array[3].toDouble()};
}

MemoryShots memoryShots(Database &db, const QList<qint64> &ids,
                        const std::function<bool(const QString &mimeType, const QString &name)> &canPlayVideo)
{
    MemoryShots result;
    if (ids.isEmpty())
        return result;
    auto s = db.prepare(
        u"SELECT fileId, kind, mimeType, name, etag, hasPreview, width, height, coalesce(capturedAt, modifiedAt), "
        u"isFavorite, latitude, longitude, place, duration, livePhotoPeer FROM media "
        u"WHERE isArchived = 0 AND isLivePhotoVideo = 0 AND fileId IN ("_s +
        store::idList(ids) + u") ORDER BY coalesce(capturedAt, modifiedAt), fileId"_s);
    while (s.step()) {
        FilmShot shot;
        FilmShotSource source;
        shot.fileId = source.fileId = s.int64(0);
        const bool video = s.text(1) == u"video";
        source.mimeType = s.text(2);
        source.name = s.text(3);
        source.etag = s.text(4);
        source.hasPreview = s.boolean(5);
        source.width = s.isNull(6) ? 0 : s.integer(6);
        source.height = s.isNull(7) ? 0 : s.integer(7);
        shot.date = source.date = s.real(8);
        shot.isFavorite = s.boolean(9);
        shot.location = filmGeoPoint(s.isNull(10) ? std::nullopt : std::optional(s.real(10)),
                                     s.isNull(11) ? std::nullopt : std::optional(s.real(11)));
        shot.place = source.place = s.text(12);
        source.livePeer = s.isNull(14) ? 0 : s.int64(14);
        if (source.width > 0 && source.height > 0)
            shot.aspectRatio = double(source.width) / source.height;
        if (video && canPlayVideo(source.mimeType, source.name)) {
            shot.kind = FilmShot::Kind::Video;
            shot.clip = s.isNull(13) ? FilmPlan::longestClip : s.real(13);
        } else if (!video && source.livePeer > 0) {
            shot.kind = FilmShot::Kind::LivePhoto;
            shot.clip = FilmPlan::liveMotion;
        }
        result.shots.push_back(shot);
        result.sources.push_back(source);
    }
    // Recognize's face boxes: where the camera should look.
    auto f = db.prepare(u"SELECT fileId, box FROM personItem WHERE box IS NOT NULL AND fileId IN ("_s +
                        store::idList(ids) + u')');
    while (f.step()) {
        if (const auto box = boxFromJson(f.text(1)))
            result.faces[f.int64(0)].push_back(*box);
    }
    return result;
}

std::vector<FilmShotSource> throughTheYearsFaces(Database &db, const QString &person)
{
    std::vector<FilmShotSource> faces;
    auto s = db.prepare(u"SELECT m.fileId, m.etag, m.mimeType, m.name, m.hasPreview, m.width, m.height, "
                        u"coalesce(m.capturedAt, m.modifiedAt), m.isFavorite, p.box FROM personItem p "
                        u"JOIN media m ON m.fileId = p.fileId WHERE p.person = ? AND m.isArchived = 0 "
                        u"AND m.kind = 'image' AND m.isLivePhotoVideo = 0"_s);
    s.bind(1, person);
    std::vector<ThroughTheYears::Sample> samples;
    QHash<qint64, FilmShotSource> byId;
    while (s.step()) {
        FilmShotSource source;
        source.fileId = s.int64(0);
        source.etag = s.text(1);
        source.mimeType = s.text(2);
        source.name = s.text(3);
        source.hasPreview = s.boolean(4);
        source.width = s.isNull(5) ? 0 : s.integer(5);
        source.height = s.isNull(6) ? 0 : s.integer(6);
        source.date = s.real(7);
        source.face = boxFromJson(s.text(9));
        const double aspect = source.width > 0 && source.height > 0 ? double(source.width) / source.height : 4.0 / 3;
        samples.push_back({source.fileId, source.date, source.face, s.boolean(8), aspect});
        byId.insert(source.fileId, source);
    }
    // Within a period the best face that can be lined up: without landmarks, a box wide enough to estimate the
    // eyes from.
    for (const auto &group : ThroughTheYears::candidates(samples)) {
        for (const auto &pick : group) {
            const auto &source = byId[pick.sample.fileId];
            if (source.face && source.face->width >= ThroughTheYears::smallestEstimatedFace && source.width > 0 &&
                source.height > 0) {
                faces.push_back(source);
                break;
            }
        }
    }
    return faces;
}

YearReviewRows yearReviewRows(Database &db)
{
    YearReviewRows result;
    {
        auto s = db.prepare(
            u"SELECT fileId, coalesce(capturedAt, modifiedAt), kind, isFavorite, latitude, longitude, place, "
            u"placeCountry, etag, mimeType, hasPreview FROM media WHERE isLivePhotoVideo = 0 AND isArchived = 0"_s);
        while (s.step()) {
            YearReviewItem item;
            item.fileId = s.int64(0);
            item.date = s.real(1);
            item.isVideo = s.text(2) == u"video";
            item.isFavorite = s.boolean(3);
            item.location = filmGeoPoint(s.optReal(4), s.optReal(5));
            item.place = s.text(6);
            item.country = s.text(7);
            result.previews.insert(item.fileId, {s.text(8), s.text(9), s.boolean(10)});
            result.memoryItems.push_back({item.fileId, item.date, item.isFavorite, item.place});
            result.items.push_back(std::move(item));
        }
    }
    // Named people per photo (Recognize's unnamed clusters are named by a number and left out).
    QHash<qint64, QStringList> peopleOf;
    {
        auto s = db.prepare(u"SELECT fileId, person FROM personItem"_s);
        while (s.step())
            peopleOf[s.int64(0)].append(s.text(1));
    }
    for (auto &item : result.items)
        item.people = peopleOf.value(item.fileId);

    return result;
}

std::vector<FilmPerson> namedPeople(Database &db, int minimumPhotos, int limit)
{
    std::vector<FilmPerson> result;
    auto s =
        db.prepare(u"SELECT p.name, p.coverFileId, p.coverBox, count(i.fileId) AS n FROM person p "
                   u"JOIN personItem i ON i.person = p.name GROUP BY p.name HAVING n >= ? ORDER BY n DESC, p.name"_s);
    s.bind(1, qint64(minimumPhotos));
    while (s.step() && int(result.size()) < limit) {
        const QString name = s.text(0);
        bool numeric = false;
        name.toLongLong(&numeric);
        if (name.isEmpty() || numeric)
            continue;
        const qint64 cover = s.isNull(1) ? 0 : s.int64(1);
        const auto array = QJsonDocument::fromJson(s.text(2).toUtf8()).array();
        const QRectF box = array.size() == 4 ? QRectF(array[0].toDouble(), array[1].toDouble(), array[2].toDouble(),
                                                      array[3].toDouble())
                                             : QRectF();
        result.push_back({name, s.integer(3), cover, box});
    }
    return result;
}

} // namespace ncp::store::FilmQueries
