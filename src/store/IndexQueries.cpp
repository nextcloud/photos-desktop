// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "IndexQueries.h"

#include "Outbox.h"

#include <QJsonArray>
#include <QJsonDocument>

#include <cmath>
#include <numbers>

using namespace Qt::StringLiterals;

namespace ncp::store::IndexQueries {

namespace {
QList<FileId> ids(Database &db, const QString &sql, const QList<SqlValue> &args = {})
{
    QList<FileId> list;
    auto statement = db.prepare(sql);
    statement.bindAll(args);
    while (statement.step())
        list.append(statement.int64(0));
    return list;
}
/// The box of the index around a coordinate (a little larger than `radius`), as in TravelQueries.swift.
QString nearCondition(const domain::GeoCoordinate &center, double radius, QList<SqlValue> &args)
{
    const double latitudeReach = radius / 111'195;
    const double scale =
        std::max(std::cos(std::min(89.9, std::abs(center.latitude) + latitudeReach) * std::numbers::pi / 180), 1e-3);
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

const QString locatedSql =
    u"SELECT fileId, timestamp, latitude, longitude, place, placeCountry, isFavorite FROM media "
    u"WHERE isLivePhotoVideo = 0 AND isArchived = 0 AND latitude IS NOT NULL AND longitude IS NOT NULL"_s;

std::vector<domain::LocatedItem> fetchLocated(Database &db, const QString &sql, const QList<SqlValue> &args)
{
    std::vector<domain::LocatedItem> result;
    auto statement = db.prepare(sql);
    statement.bindAll(args);
    while (statement.step()) {
        auto item =
            domain::LocatedItem::make(statement.int64(0), statement.real(1), statement.real(2), statement.real(3),
                                      statement.text(4), statement.text(5), statement.boolean(6));
        if (item.coordinate.isValid())
            result.push_back(item);
    }
    return result;
}

} // namespace

QHash<QString, QSet<QString>> namesInFolders(Database &db, const QSet<QString> &folders)
{
    QHash<QString, QSet<QString>> existing;
    for (const auto &folder : folders) {
        const QString prefix = folder == u"/" ? folder : folder + u'/';
        auto s = db.prepare(
            u"SELECT name FROM media WHERE substr(path, 1, ?) = ? AND instr(substr(path, ? + 1), '/') = 0"_s);
        s.bindAll({qint64(prefix.size()), prefix, qint64(prefix.size())});
        while (s.step())
            existing[folder].insert(s.text(0));
    }
    return existing;
}

void queueRename(AccountStore &store, const MediaItem &item, const QString &destination)
{
    PendingOperation op;
    op.kind = PendingOperation::Kind::Move;
    op.fileId = item.fileId;
    op.path = item.path;
    op.etag = item.etag;
    op.payload[u"destination"_s] = destination;
    OutboxQueue::enqueue(store, op);
    store.db().run(u"UPDATE media SET name = ? WHERE fileId = ?"_s, {destination.section(u'/', -1), item.fileId});
}

QList<FileId> recentLocatedIds(Database &db, int limit)
{
    auto s =
        db.prepare(u"SELECT fileId FROM media WHERE latitude IS NOT NULL AND longitude IS NOT NULL AND isArchived = 0 "
                   u"AND isLivePhotoVideo = 0 AND NOT (latitude = 0 AND longitude = 0) "
                   u"ORDER BY coalesce(capturedAt, modifiedAt) DESC LIMIT ?"_s);
    s.bind(1, qint64(limit));
    QList<FileId> recent;
    while (s.step())
        recent.append(s.int64(0));
    return recent;
}

QStringList knownFolders(Database &db, int limit)
{
    QStringList folders;
    auto s = db.prepare(
        u"SELECT DISTINCT rtrim(path, replace(path, '/', '')) AS folder FROM media WHERE mountType = '' ORDER BY folder LIMIT ?"_s);
    s.bind(1, qint64(limit));
    while (s.step()) {
        QString folder = s.text(0);
        if (folder.size() > 1 && folder.endsWith(u'/'))
            folder.chop(1);
        folders.append(folder);
    }
    return folders;
}

std::optional<QString> ownAlbumId(Database &db, const QString &title)
{
    const auto existing =
        db.scalar(u"SELECT id FROM album WHERE kind = 'own' AND lower(title) = ?"_s, {title.toLower()});
    if (!existing)
        return std::nullopt;
    return existing->toString();
}

QList<FileId> duplicateCandidateIds(Database &db)
{
    return ids(
        db,
        u"WITH visible AS (SELECT fileId, size, CAST(capturedAt AS INTEGER) AS second, width, height FROM media "
        u"WHERE isLivePhotoVideo = 0 AND isArchived = 0 AND size > 0 AND capturedAt IS NOT NULL AND width IS NOT NULL "
        u"AND height IS NOT NULL), keys AS (SELECT size, second, width, height FROM visible GROUP BY size, second, "
        u"width, "
        u"height HAVING count(*) >= 2) SELECT visible.fileId FROM visible JOIN keys USING (size, second, width, height)"_s);
}

QList<FileId> freeUpCandidateIds(Database &db, const QStringList &screenshotLikePatterns)
{
    QStringList likes;
    QList<SqlValue> args;
    for (const auto &pattern : screenshotLikePatterns) {
        likes.append(u"name LIKE ?"_s);
        args.append(pattern);
    }
    return ids(db,
               u"SELECT fileId FROM media WHERE isLivePhotoVideo = 0 AND isArchived = 0 AND (kind = 'video' "
               u"OR (kind = 'image' AND (lower(mimeType) = 'image/png' OR "_s +
                   likes.join(u" OR "_s) + u")))"_s,
               args);
}

std::vector<domain::LocatedItem> locatedItems(Database &db)
{
    return fetchLocated(db, locatedSql, {});
}

std::vector<domain::LocatedItem> locatedItemsNear(Database &db, const domain::GeoCoordinate &center, double radius)
{
    QList<SqlValue> args;
    const QString condition = nearCondition(center, radius, args);
    return fetchLocated(db, locatedSql + u" AND "_s + condition, args);
}

QHash<FileId, QString> etags(Database &db, const QList<FileId> &ids)
{
    QHash<FileId, QString> result;
    if (ids.isEmpty())
        return result;
    auto s = db.prepare(u"SELECT fileId, etag FROM media WHERE fileId IN ("_s + idList(ids) + u')');
    while (s.step())
        result.insert(s.int64(0), s.text(1));
    return result;
}

QHash<FileId, QString> blurhashes(Database &db, const QList<FileId> &ids)
{
    QHash<FileId, QString> hashes;
    const QString in = idList(ids);
    auto statement =
        db.prepare(u"SELECT fileId, blurhash FROM media WHERE blurhash IS NOT NULL AND fileId IN ("_s + in + u')');
    while (statement.step())
        hashes.insert(statement.int64(0), statement.text(1));
    if (hashes.size() < ids.size()) {
        // Children of other people's albums live in collectionMedia.
        auto other = db.prepare(
            u"SELECT fileId, json_extract(item, '$.blurhash') FROM collectionMedia WHERE fileId IN ("_s + in + u')');
        while (other.step()) {
            if (!hashes.contains(other.int64(0)) && !other.isNull(1))
                hashes.insert(other.int64(0), other.text(1));
        }
    }
    return hashes;
}

QList<FileId> albumFileIds(Database &db, const QString &albumId)
{
    return ids(db, u"SELECT fileId FROM albumItem WHERE albumId = ?"_s, {albumId});
}

QList<FileId> ownVisibleIdsBetween(Database &db, double from, double to)
{
    return ids(db,
               u"SELECT fileId FROM media WHERE mountType = '' AND isArchived = 0 AND isLivePhotoVideo = 0 "
               u"AND coalesce(capturedAt, modifiedAt) BETWEEN ? AND ?"_s,
               {from, to});
}

QHash<FileId, QRectF> personFaceBoxes(Database &db, const QString &person)
{
    QHash<FileId, QRectF> faces;
    auto s = db.prepare(u"SELECT fileId, box FROM personItem WHERE person = ? AND box IS NOT NULL"_s);
    s.bind(1, person);
    while (s.step()) {
        // Recognize's box as the store keeps it: [x, y, width, height] in fractions of the picture.
        const auto box = QJsonDocument::fromJson(s.text(1).toUtf8()).array();
        if (box.size() != 4)
            continue;
        const QRectF face(box[0].toDouble(), box[1].toDouble(), box[2].toDouble(), box[3].toDouble());
        const qint64 id = s.int64(0);
        // A person can be found twice in one photo (mirror, poster): the larger face counts.
        if (face.isValid() && face.width() > faces.value(id).width())
            faces.insert(id, face);
    }
    return faces;
}

bool hasPendingCollaborators(Database &db, const QString &albumId)
{
    return db
        .scalar(u"SELECT 1 FROM operation WHERE kind = 'albumCollaborators' AND state = 'pending' "
                u"AND json_extract(payload, '$.albumId') = ? LIMIT 1"_s,
                {albumId})
        .has_value();
}

} // namespace ncp::store::IndexQueries
