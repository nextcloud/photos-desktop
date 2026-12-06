// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "AmbientStore.h"

#include "domain/Memories.h"
#include "SearchStore.h"

#include <QDateTime>

using namespace Qt::StringLiterals;

namespace ncp::store::Ambient {

namespace {

Photo fromGrid(const GridItem &item)
{
    return Photo{item.fileId, item.etag,       item.mimeType,   item.width,
                 item.height, item.isFavorite, item.hasPreview, item.collectionPath};
}

/// Drops archived photos and Live Photo videos that a collection lists (albums do not know about either).
void dropHidden(AccountStore &store, std::vector<Photo> &photos)
{
    if (photos.empty())
        return;
    QList<qint64> ids;
    for (const auto &photo : photos)
        ids.append(photo.fileId);
    QSet<qint64> hidden;
    auto statement = store.db().prepare(
        u"SELECT fileId FROM media WHERE (isArchived = 1 OR isLivePhotoVideo = 1) AND fileId IN ("_s + idList(ids) +
        u')');
    while (statement.step())
        hidden.insert(statement.int64(0));
    std::erase_if(photos, [&hidden](const Photo &photo) { return hidden.contains(photo.fileId); });
}

std::vector<Photo> stills(const std::vector<GridItem> &items, int limit)
{
    std::vector<Photo> result;
    for (const auto &item : items) {
        if (item.isVideo || item.mimeType.startsWith(u"video/"))
            continue;
        result.push_back(fromGrid(item));
        if (int(result.size()) >= limit * 2) // headroom for the hidden ones
            break;
    }
    return result;
}

QList<qint64> memoryIds(AccountStore &store, const QString &memoryId)
{
    const auto items = Discover::memoryItems(store.db());
    const domain::CalendarContext calendar;
    std::vector<domain::Memory> memories = domain::Memories::onThisDay(items, QDateTime::currentDateTime(), calendar);
    QList<qint64> onThisDay;
    for (const auto &memory : memories)
        onThisDay += memory.items;
    if (auto recap = domain::Memories::yearRecap(items, std::nullopt, calendar))
        memories.push_back(std::move(*recap));
    for (auto &trip : domain::Memories::trips(items, calendar))
        memories.push_back(std::move(trip));
    for (const auto &memory : memories) {
        if (memory.id == memoryId)
            return memory.items;
    }
    return onThisDay;
}

} // namespace

std::vector<Photo> photos(AccountStore &store, const QString &source, const QString &key, int limit)
{
    MediaFilter filter;
    filter.kind = MediaFilter::Kind::Photos;
    if (source == u"favorites") {
        filter.favoritesOnly = true;
    } else if (source == u"album") {
        filter.source = MediaFilter::Source::Album;
        filter.key = key;
        filter.kind = MediaFilter::Kind::All; // collection children carry no kind: videos are dropped below
    } else if (source == u"person") {
        filter.source = MediaFilter::Source::Person;
        filter.key = key;
        filter.kind = MediaFilter::Kind::All;
    } else if (source == u"memory" || source == u"ids") {
        filter.source = MediaFilter::Source::Ids;
        if (source == u"memory") {
            filter.ids = memoryIds(store, key);
        } else {
            for (const auto &part : key.split(u',', Qt::SkipEmptyParts))
                filter.ids.append(part.trimmed().toLongLong());
        }
        if (filter.ids.isEmpty())
            return {};
    }
    auto result = stills(store.gridItems(filter), limit);
    dropHidden(store, result);
    if (int(result.size()) > limit)
        result.resize(size_t(limit));
    return result;
}

std::optional<DailyPhoto> photoOfDay(AccountStore &store, double now, const QSet<FileId> &recentlyShown)
{
    const QDate today = QDateTime::fromSecsSinceEpoch(qint64(now)).date();
    QStringList days;
    for (int offset = -domain::PhotoOfDay::nearbyDays; offset <= domain::PhotoOfDay::nearbyDays; ++offset)
        days << u"'"_s + today.addDays(offset).toString(u"MM-dd"_s) + u"'"_s;
    static const QString columns =
        u"SELECT m.fileId, coalesce(m.capturedAt, m.modifiedAt) AS t, m.isFavorite, coalesce(m.width, 0), "
        u"coalesce(m.height, 0), "
        u"m.name, m.mimeType, coalesce(m.place, ''), EXISTS (SELECT 1 FROM personItem p WHERE p.fileId = m.fileId) "
        u"FROM media m WHERE m.kind = 'image' AND m.isLivePhotoVideo = 0 AND m.isArchived = 0 "_s;
    const auto read = [](Statement &statement) {
        std::vector<domain::PhotoOfDayCandidate> result;
        while (statement.step()) {
            domain::PhotoOfDayCandidate c;
            c.fileId = statement.int64(0);
            c.timestamp = statement.real(1);
            c.isFavorite = statement.boolean(2);
            c.width = statement.integer(3);
            c.height = statement.integer(4);
            c.name = statement.text(5);
            c.mimeType = statement.text(6);
            c.place = statement.text(7);
            c.hasPeople = statement.boolean(8);
            result.push_back(c);
        }
        return result;
    };
    auto nearby = store.db().prepare(columns + u"AND strftime('%m-%d', t, 'unixepoch', 'localtime') IN ("_s +
                                     days.join(u',') + u") AND t < ?"_s);
    nearby.bind(1, double(QDateTime(QDate(today.year(), 1, 1), QTime(0, 0)).toSecsSinceEpoch()));
    const auto onThisDay = read(nearby);
    auto favoriteStatement = store.db().prepare(columns + u"AND m.isFavorite = 1 ORDER BY t DESC LIMIT 3000"_s);
    const auto favorites = read(favoriteStatement);
    const auto choice = domain::PhotoOfDay::choose(now, onThisDay, favorites, recentlyShown);
    if (!choice)
        return std::nullopt;
    const auto item = store.item(choice->fileId);
    if (!item)
        return std::nullopt;
    Photo photo{item->fileId,
                item->etag,
                item->mimeType,
                item->width.value_or(0),
                item->height.value_or(0),
                item->isFavorite,
                item->hasPreview,
                {}};
    return DailyPhoto{*choice, photo};
}

QSet<FileId> idsWithBlurhash(Database &db, const QList<FileId> &ids)
{
    QSet<FileId> withBlurhash;
    auto statement =
        db.prepare(u"SELECT fileId FROM media WHERE blurhash IS NOT NULL AND blurhash != '' AND fileId IN ("_s +
                   idList(ids) + u')');
    while (statement.step())
        withBlurhash.insert(statement.int64(0));
    return withBlurhash;
}

} // namespace ncp::store::Ambient
