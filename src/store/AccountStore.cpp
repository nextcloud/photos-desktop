// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "AccountStore.h"
#include "SmartOfflineStore.h" // memory-perf
#include "SyncFolderTree.h"    // memory-perf
#include "UploadQueueStore.h"

#include "SearchStore.h"
#include "CullStore.h" // photographer
#include "OrganizeStore.h" // organize
#include "FamilyStore.h" // delight-b
#include "SmartAlbumStore.h" // create-finish
#include "CacheImportanceStore.h" // d8-quality

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>

using namespace Qt::StringLiterals;

namespace ncp::store {

// MARK: - JSON of media items (collection media that is not part of the timeline index)

QJsonObject mediaItemToJson(const MediaItem &item)
{
    QJsonObject json{
        {u"fileId"_s, item.fileId},        {u"path"_s, item.path},
        {u"name"_s, item.name},            {u"mimeType"_s, item.mimeType},
        {u"kind"_s, toString(item.kind)},  {u"size"_s, item.size},
        {u"etag"_s, item.etag},            {u"modifiedAt"_s, item.modifiedAt},
        {u"isFavorite"_s, item.isFavorite}, {u"permissions"_s, item.permissions.raw},
        {u"mountType"_s, item.mountType},  {u"ownerId"_s, item.ownerId},
        {u"hasPreview"_s, item.hasPreview}, {u"blurhash"_s, item.blurhash},
        {u"place"_s, item.place},          {u"caption"_s, item.caption},
    };
    auto put = [&](const QString &key, const auto &value) {
        if (value)
            json[key] = *value;
    };
    put(u"capturedAt"_s, item.capturedAt);
    put(u"uploadedAt"_s, item.uploadedAt);
    put(u"width"_s, item.width);
    put(u"height"_s, item.height);
    put(u"latitude"_s, item.latitude);
    put(u"longitude"_s, item.longitude);
    put(u"duration"_s, item.duration);
    if (item.livePhotoPeer)
        json[u"livePhotoPeer"_s] = *item.livePhotoPeer;
    return json;
}

MediaItem mediaItemFromJson(const QJsonObject &json)
{
    MediaItem item;
    item.fileId = json[u"fileId"].toInteger();
    item.path = json[u"path"].toString();
    item.name = json[u"name"].toString();
    item.mimeType = json[u"mimeType"].toString();
    item.kind = mediaKindFromString(json[u"kind"].toString()).value_or(MediaKind::Image);
    item.size = json[u"size"].toInteger();
    item.etag = json[u"etag"].toString();
    item.modifiedAt = json[u"modifiedAt"].toDouble();
    item.isFavorite = json[u"isFavorite"].toBool();
    item.permissions.raw = json[u"permissions"].toString();
    item.mountType = json[u"mountType"].toString();
    item.ownerId = json[u"ownerId"].toString();
    item.hasPreview = json[u"hasPreview"].toBool(true);
    item.blurhash = json[u"blurhash"].toString();
    item.place = json[u"place"].toString();
    item.caption = json[u"caption"].toString();
    auto getD = [&](const char16_t *key) -> std::optional<double> {
        const auto v = json[QString::fromUtf16(key)];
        return v.isDouble() ? std::optional(v.toDouble()) : std::nullopt;
    };
    auto getI = [&](const char16_t *key) -> std::optional<int> {
        const auto v = json[QString::fromUtf16(key)];
        return v.isDouble() ? std::optional(v.toInt()) : std::nullopt;
    };
    item.capturedAt = getD(u"capturedAt");
    item.uploadedAt = getD(u"uploadedAt");
    item.width = getI(u"width");
    item.height = getI(u"height");
    item.latitude = getD(u"latitude");
    item.longitude = getD(u"longitude");
    item.duration = getD(u"duration");
    if (json[u"livePhotoPeer"].isDouble())
        item.livePhotoPeer = json[u"livePhotoPeer"].toInteger();
    return item;
}

// MARK: - Schema

AccountStore::AccountStore(const QString &path, Database::Mode mode)
    : m_db(path, mode)
{
}

static const char16_t *const schemaV1 = uR"SQL(
CREATE TABLE IF NOT EXISTS media (
    fileId INTEGER PRIMARY KEY,
    path TEXT NOT NULL,
    name TEXT NOT NULL,
    mimeType TEXT NOT NULL,
    kind TEXT NOT NULL,
    size INTEGER NOT NULL DEFAULT 0,
    etag TEXT NOT NULL DEFAULT '',
    modifiedAt REAL NOT NULL,
    uploadedAt REAL,
    capturedAt REAL,
    captureOffset INTEGER,
    width INTEGER,
    height INTEGER,
    latitude REAL,
    longitude REAL,
    altitude REAL,
    place TEXT,
    placeCountry TEXT,
    isFavorite INTEGER NOT NULL DEFAULT 0,
    permissions TEXT NOT NULL DEFAULT '',
    mountType TEXT NOT NULL DEFAULT '',
    ownerId TEXT,
    ownerDisplayName TEXT,
    hasPreview INTEGER NOT NULL DEFAULT 1,
    blurhash TEXT,
    livePhotoPeer INTEGER,
    isLivePhotoVideo INTEGER NOT NULL DEFAULT 0,
    caption TEXT,
    isArchived INTEGER NOT NULL DEFAULT 0,
    duration REAL,
    timestamp REAL GENERATED ALWAYS AS (coalesce(capturedAt, modifiedAt)) VIRTUAL
);
CREATE INDEX IF NOT EXISTS media_timeline ON media(
    coalesce(capturedAt, modifiedAt) DESC, fileId DESC, kind, isFavorite, livePhotoPeer, width, height, duration,
    isLivePhotoVideo, isArchived)
    WHERE isLivePhotoVideo = 0 AND isArchived = 0;
CREATE INDEX IF NOT EXISTS media_favorite_timestamp ON media(coalesce(capturedAt, modifiedAt) DESC, fileId DESC)
    WHERE isFavorite = 1;
CREATE INDEX IF NOT EXISTS media_map ON media(latitude, longitude, isLivePhotoVideo, isArchived)
    WHERE latitude IS NOT NULL;
CREATE INDEX IF NOT EXISTS media_place ON media(place);
CREATE INDEX IF NOT EXISTS media_path ON media(path);
CREATE INDEX IF NOT EXISTS media_peer ON media(livePhotoPeer);
CREATE INDEX IF NOT EXISTS media_uploadedAt ON media(uploadedAt);

CREATE TABLE IF NOT EXISTS album (
    id TEXT PRIMARY KEY,
    kind TEXT NOT NULL,
    name TEXT NOT NULL,
    title TEXT NOT NULL,
    ownerId TEXT,
    ownerDisplayName TEXT,
    location TEXT NOT NULL DEFAULT '',
    albumDescription TEXT NOT NULL DEFAULT '',
    coverFileId INTEGER,
    lastPhotoFileId INTEGER,
    itemCount INTEGER NOT NULL DEFAULT 0,
    dateStart REAL,
    dateEnd REAL,
    filters TEXT,
    collaborators TEXT,
    serverAlbumId INTEGER,
    lastModified REAL,
    publicToken TEXT,
    fetchedAt REAL,
    contentFetchedAt REAL
);
CREATE TABLE IF NOT EXISTS albumItem (
    albumId TEXT NOT NULL REFERENCES album(id) ON DELETE CASCADE,
    fileId INTEGER NOT NULL,
    childName TEXT NOT NULL,
    origin TEXT,
    ownerPath TEXT,
    position INTEGER NOT NULL DEFAULT 0,
    PRIMARY KEY (albumId, fileId)
);
CREATE INDEX IF NOT EXISTS albumItem_file ON albumItem(fileId);
CREATE INDEX IF NOT EXISTS albumItem_position ON albumItem(albumId, position);
CREATE TABLE IF NOT EXISTS collectionMedia (fileId INTEGER PRIMARY KEY, item TEXT NOT NULL);

CREATE TABLE IF NOT EXISTS place (
    name TEXT PRIMARY KEY,
    countryCode TEXT,
    itemCount INTEGER NOT NULL DEFAULT 0,
    coverFileId INTEGER
);
CREATE TABLE IF NOT EXISTS placeItem (
    place TEXT NOT NULL REFERENCES place(name) ON DELETE CASCADE,
    fileId INTEGER NOT NULL,
    PRIMARY KEY (place, fileId)
);
CREATE TABLE IF NOT EXISTS person (
    name TEXT PRIMARY KEY,
    itemCount INTEGER NOT NULL DEFAULT 0,
    coverFileId INTEGER,
    coverBox TEXT
);
CREATE TABLE IF NOT EXISTS personItem (
    person TEXT NOT NULL REFERENCES person(name) ON DELETE CASCADE ON UPDATE CASCADE,
    detectionId INTEGER NOT NULL,
    fileId INTEGER NOT NULL,
    childName TEXT NOT NULL,
    box TEXT,
    PRIMARY KEY (person, detectionId)
);
CREATE INDEX IF NOT EXISTS personItem_file ON personItem(fileId);
CREATE TABLE IF NOT EXISTS tag (
    id INTEGER PRIMARY KEY,
    name TEXT NOT NULL,
    isUserVisible INTEGER NOT NULL DEFAULT 1,
    isUserAssignable INTEGER NOT NULL DEFAULT 1,
    canAssign INTEGER NOT NULL DEFAULT 1,
    itemCount INTEGER NOT NULL DEFAULT 0,
    coverFileId INTEGER,
    color TEXT
);
CREATE TABLE IF NOT EXISTS tagItem (
    tagId INTEGER NOT NULL REFERENCES tag(id) ON DELETE CASCADE,
    fileId INTEGER NOT NULL,
    PRIMARY KEY (tagId, fileId)
);

CREATE TABLE IF NOT EXISTS operation (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    kind TEXT NOT NULL,
    payload TEXT NOT NULL,
    fileId INTEGER,
    etag TEXT,
    state TEXT NOT NULL DEFAULT 'pending',
    attempts INTEGER NOT NULL DEFAULT 0,
    lockedAttempts INTEGER NOT NULL DEFAULT 0,
    lastError TEXT,
    createdAt REAL NOT NULL,
    nextAttemptAt REAL
);
CREATE INDEX IF NOT EXISTS operation_file ON operation(fileId, id);

CREATE TABLE IF NOT EXISTS offlinePin (id TEXT PRIMARY KEY, title TEXT NOT NULL, createdAt REAL NOT NULL);
CREATE TABLE IF NOT EXISTS offlineFile (
    fileId INTEGER PRIMARY KEY,
    etag TEXT NOT NULL,
    localPath TEXT NOT NULL,
    bytes INTEGER NOT NULL,
    downloadedAt REAL NOT NULL
);
CREATE TABLE IF NOT EXISTS faceDetections (fileId INTEGER PRIMARY KEY, detections TEXT NOT NULL, fetchedAt REAL NOT NULL);
CREATE TABLE IF NOT EXISTS exifCache (fileId INTEGER PRIMARY KEY, etag TEXT NOT NULL, "values" TEXT NOT NULL);
CREATE TABLE IF NOT EXISTS syncState (key TEXT PRIMARY KEY, value TEXT);
CREATE TABLE IF NOT EXISTS reconcileUnseen (fileId INTEGER PRIMARY KEY);
CREATE TABLE IF NOT EXISTS reconcileSuspect (fileId INTEGER PRIMARY KEY);
CREATE TABLE IF NOT EXISTS recentlyViewed (fileId INTEGER PRIMARY KEY, viewedAt REAL NOT NULL);

-- Backup ledger of the desktop (SPEC §7.17.3).
CREATE TABLE IF NOT EXISTS backupFile (
    sourceId TEXT NOT NULL,
    relativePath TEXT NOT NULL,
    size INTEGER NOT NULL,
    mtime REAL NOT NULL,
    sha256 TEXT,
    captureTime REAL,
    state TEXT NOT NULL,
    serverPath TEXT,
    serverFileId INTEGER,
    serverEtag TEXT,
    matchedBy TEXT,
    attempts INTEGER NOT NULL DEFAULT 0,
    lastError TEXT,
    checkedAt REAL,
    updatedAt REAL NOT NULL,
    PRIMARY KEY (sourceId, relativePath)
);
CREATE INDEX IF NOT EXISTS backupFile_state ON backupFile(state);
CREATE INDEX IF NOT EXISTS backupFile_sha ON backupFile(sha256);

-- Full-text index of the library (SPEC SR-3): trigram tokens, rowid = fileId, kept by triggers.
CREATE TRIGGER IF NOT EXISTS media_search_insert AFTER INSERT ON media BEGIN
    INSERT INTO searchIndex(rowid, text) VALUES (NEW.fileId,
        concat_ws(' ', NEW.name, NEW.place, NEW.placeCountry, NEW.caption,
                  nullif(rtrim(rtrim(NEW.path, replace(NEW.path, '/', '')), '/'), '')));
END;
CREATE TRIGGER IF NOT EXISTS media_search_update AFTER UPDATE OF name, path, place, placeCountry, caption ON media
WHEN OLD.name IS NOT NEW.name OR OLD.path IS NOT NEW.path OR OLD.place IS NOT NEW.place
    OR OLD.placeCountry IS NOT NEW.placeCountry OR OLD.caption IS NOT NEW.caption
BEGIN
    DELETE FROM searchIndex WHERE rowid = NEW.fileId;
    INSERT INTO searchIndex(rowid, text) VALUES (NEW.fileId,
        concat_ws(' ', NEW.name, NEW.place, NEW.placeCountry, NEW.caption,
                  nullif(rtrim(rtrim(NEW.path, replace(NEW.path, '/', '')), '/'), '')));
END;
CREATE TRIGGER IF NOT EXISTS media_search_delete AFTER DELETE ON media BEGIN
    DELETE FROM searchIndex WHERE rowid = OLD.fileId;
END;
)SQL";

/// The full-text index of the library (SPEC SR-3); the triggers on `media` keep it.
static void createSearchIndex(Database &db)
{
    // Diacritic-insensitive trigrams need SQLite 3.45; older libraries get plain trigrams.
    try {
        db.exec(
            u"CREATE VIRTUAL TABLE IF NOT EXISTS searchIndex USING fts5(text, tokenize = 'trigram remove_diacritics 1', columnsize = 0)"_s);
    } catch (const SqlError &) {
        db.exec(
            u"CREATE VIRTUAL TABLE IF NOT EXISTS searchIndex USING fts5(text, tokenize = 'trigram', columnsize = 0)"_s);
    }
}

void AccountStore::migrate()
{
    const int version = m_db.userVersion();
    if (version >= schemaVersion)
        return;
    m_db.transaction([&] {
        if (version < 1) {
            createSearchIndex(m_db);
            m_db.exec(QString::fromUtf16(schemaV1));
        }
        // Backup (SPEC §7.17.3, D3): what the matcher needs of a local file that is not on the server yet, so a later
        // pass can match and upload it from the ledger without reading the file again.
        if (version < 2) {
            m_db.exec(u"ALTER TABLE backupFile ADD COLUMN kind TEXT"_s);
            m_db.exec(u"ALTER TABLE backupFile ADD COLUMN pixelWidth INTEGER"_s);
            m_db.exec(u"ALTER TABLE backupFile ADD COLUMN pixelHeight INTEGER"_s);
            m_db.exec(u"CREATE INDEX IF NOT EXISTS backupFile_serverFileId ON backupFile(serverFileId)"_s);
        }
        // share-offline (SPEC §7.19): the photos of an offline selection; album and place pins use their collection.
        if (version < 3) {
            m_db.exec(u"CREATE TABLE IF NOT EXISTS offlinePinItem (pinId TEXT NOT NULL, fileId INTEGER NOT NULL, "
                      u"PRIMARY KEY (pinId, fileId))"_s);
        }
        if (version < 4) {
            // Editing (D5): the local copy of the photos' edit recipes (EDIT-FORMAT §1–2). `json` NULL with
            // pending 2 is a revert that has not reached the server; `etag` is the server version it is based on.
            m_db.exec(QString::fromUtf16(uR"SQL(
CREATE TABLE IF NOT EXISTS editRecipe (
    fileId INTEGER PRIMARY KEY,
    json TEXT,
    etag TEXT,
    updatedAt REAL NOT NULL DEFAULT 0,
    newerFormat INTEGER NOT NULL DEFAULT 0,
    pending INTEGER NOT NULL DEFAULT 0
);
)SQL"));
        }
        // Discover: smart albums kept on this device (SPEC §7.7, Apple SR-5).
        if (version < 5)
            Discover::createSmartAlbumTable(m_db);
        // photographer: culling marks from the import window, similar-photo fingerprints, Insights' EXIF facts.
        if (version < 6)
            CullStore::createSchema(m_db);
        // organize: smart album rules, folder rules and their log, the library import journal (Apple §15.7, §16.4).
        if (version < 7)
            Organize::createTables(m_db);
        // delight-b: the family library's decisions (Apple §16.7.2).
        if (version < 8)
            FamilyStore::createTables(m_db);
        // create-finish: the camera's make and model for smart album rules.
        if (version < 9)
            SmartAlbums::migrate9(m_db);
        // d8-quality: the importance-aware cache (Apple §18.2): view counts, roles, albums opened.
        if (version < 10)
            CacheImportanceStore::createTables(m_db);
        // memory-perf: the folder tree of the targeted sync walk (Apple §22.4.2), the files smart offline keeps (§15.8.1).
        if (version < 11) {
            SyncFolderTree::createTables(m_db);
            SmartOfflineStore::createTables(m_db);
        }
        // Manual uploads that survive a restart (SPEC §7.16); how often and since when the server answered an outbox
        // operation with 5xx, so one that never gets through is given up (SPEC §5.4.4).
        if (version < 12) {
            UploadQueueStore::createTables(m_db);
            m_db.exec(u"ALTER TABLE operation ADD COLUMN serverErrors INTEGER NOT NULL DEFAULT 0"_s);
            m_db.exec(u"ALTER TABLE operation ADD COLUMN serverErrorSince REAL"_s);
        }
        m_db.setUserVersion(schemaVersion);
    });
}

// MARK: - Sync state

std::optional<QString> AccountStore::syncValue(const QString &key)
{
    auto statement = m_db.prepare(u"SELECT value FROM syncState WHERE key = ?"_s);
    statement.bind(1, key);
    if (!statement.step() || statement.isNull(0))
        return std::nullopt;
    return statement.text(0);
}

void AccountStore::setSyncValue(const QString &key, const std::optional<QString> &value)
{
    if (value)
        m_db.run(u"INSERT OR REPLACE INTO syncState(key, value) VALUES (?, ?)"_s, {key, *value});
    else
        m_db.run(u"DELETE FROM syncState WHERE key = ?"_s, {key});
}

std::optional<double> AccountStore::syncDouble(const QString &key)
{
    const auto value = syncValue(key);
    if (!value)
        return std::nullopt;
    bool ok = false;
    const double d = value->toDouble(&ok);
    return ok ? std::optional(d) : std::nullopt;
}

// MARK: - Index

static const QString mediaColumns =
    u"fileId, path, name, mimeType, kind, size, etag, modifiedAt, uploadedAt, capturedAt, captureOffset, width, height, "
    u"latitude, longitude, altitude, place, placeCountry, isFavorite, permissions, mountType, ownerId, ownerDisplayName, "
    u"hasPreview, blurhash, livePhotoPeer, isLivePhotoVideo, caption, isArchived, duration"_s;

static MediaItem readMedia(const Statement &s)
{
    MediaItem item;
    item.fileId = s.int64(0);
    item.path = s.text(1);
    item.name = s.text(2);
    item.mimeType = s.text(3);
    item.kind = mediaKindFromString(s.text(4)).value_or(MediaKind::Image);
    item.size = s.int64(5);
    item.etag = s.text(6);
    item.modifiedAt = s.real(7);
    item.uploadedAt = s.optReal(8);
    item.capturedAt = s.optReal(9);
    item.captureOffset = s.optInt(10);
    item.width = s.optInt(11);
    item.height = s.optInt(12);
    item.latitude = s.optReal(13);
    item.longitude = s.optReal(14);
    item.altitude = s.optReal(15);
    item.place = s.text(16);
    item.placeCountry = s.text(17);
    item.isFavorite = s.boolean(18);
    item.permissions.raw = s.text(19);
    item.mountType = s.text(20);
    item.ownerId = s.text(21);
    item.ownerDisplayName = s.text(22);
    item.hasPreview = s.boolean(23);
    item.blurhash = s.text(24);
    item.livePhotoPeer = s.optInt64(25);
    item.isLivePhotoVideo = s.boolean(26);
    item.caption = s.text(27);
    item.isArchived = s.boolean(28);
    item.duration = s.optReal(29);
    return item;
}

void AccountStore::upsert(const std::vector<MediaItem> &items, const QSet<FileId> &skip)
{
    if (items.empty())
        return;
    m_db.transaction([&] {
        auto statement = m_db.prepare(
            u"INSERT INTO media("_s + mediaColumns + u") VALUES ("_s + placeholders(30) +
            u") ON CONFLICT(fileId) DO UPDATE SET path=excluded.path, name=excluded.name, mimeType=excluded.mimeType, "
            u"kind=excluded.kind, size=excluded.size, etag=excluded.etag, modifiedAt=excluded.modifiedAt, "
            u"uploadedAt=excluded.uploadedAt, capturedAt=excluded.capturedAt, "
            u"captureOffset=coalesce(excluded.captureOffset, media.captureOffset), width=excluded.width, "
            u"height=excluded.height, latitude=excluded.latitude, longitude=excluded.longitude, altitude=excluded.altitude, "
            u"place=excluded.place, placeCountry=coalesce(excluded.placeCountry, media.placeCountry), "
            u"isFavorite=excluded.isFavorite, permissions=excluded.permissions, mountType=excluded.mountType, "
            u"ownerId=excluded.ownerId, ownerDisplayName=coalesce(excluded.ownerDisplayName, media.ownerDisplayName), "
            u"hasPreview=excluded.hasPreview, blurhash=coalesce(excluded.blurhash, media.blurhash), "
            u"livePhotoPeer=excluded.livePhotoPeer, isLivePhotoVideo=excluded.isLivePhotoVideo, "
            u"caption=coalesce(excluded.caption, media.caption), isArchived=excluded.isArchived, "
            u"duration=coalesce(excluded.duration, media.duration)"_s);
        for (const auto &item : items) {
            if (skip.contains(item.fileId))
                continue;
            statement.reset();
            statement.bindAll({item.fileId,
                               item.path,
                               item.name,
                               item.mimeType,
                               toString(item.kind),
                               item.size,
                               item.etag,
                               item.modifiedAt,
                               sqlValue(item.uploadedAt),
                               sqlValue(item.capturedAt),
                               sqlValue(item.captureOffset),
                               sqlValue(item.width),
                               sqlValue(item.height),
                               sqlValue(item.latitude),
                               sqlValue(item.longitude),
                               sqlValue(item.altitude),
                               sqlNullable(item.place),
                               sqlNullable(item.placeCountry),
                               sqlValue(item.isFavorite),
                               item.permissions.raw,
                               item.mountType,
                               sqlNullable(item.ownerId),
                               sqlNullable(item.ownerDisplayName),
                               sqlValue(item.hasPreview),
                               sqlNullable(item.blurhash),
                               sqlValue(item.livePhotoPeer),
                               sqlValue(item.isLivePhotoVideo),
                               sqlNullable(item.caption),
                               sqlValue(item.isArchived),
                               sqlValue(item.duration)});
            statement.run();
        }
    });
}

void AccountStore::deleteIndex()
{
    // One write transaction, and every other connection's write waits for it for 5 s at most (the busy timeout): it
    // must be short also for a big library. Deleting row by row through `media_search_delete` took about a second per
    // 100 000 photos on a fast computer (each row's trigrams are read and marked deleted in the FTS index), so the
    // index is dropped and created again instead, and with the trigger out of the way SQLite empties `media` and its
    // indexes without visiting the rows (the truncate optimisation).
    m_db.transaction([&] {
        const auto trigger =
            m_db.scalar(u"SELECT sql FROM sqlite_master WHERE type = 'trigger' AND name = 'media_search_delete'"_s);
        if (trigger)
            m_db.exec(u"DROP TRIGGER media_search_delete"_s);
        m_db.exec(u"DELETE FROM media"_s);
        // The truncate optimisation does not call the update hook: the observers of `media` are told here.
        m_db.markChanged(u"media"_s);
        m_db.exec(u"DROP TABLE IF EXISTS searchIndex"_s);
        createSearchIndex(m_db);
        if (trigger)
            m_db.exec(trigger->toString());
        m_db.exec(u"DELETE FROM reconcileUnseen"_s);
        m_db.exec(u"DELETE FROM reconcileSuspect"_s);
        m_db.exec(u"DELETE FROM syncState WHERE key NOT LIKE 'features%'"_s);
    });
}

int AccountStore::count()
{
    return m_db.scalar(u"SELECT count(*) FROM media"_s).value_or(0).toInt();
}

std::optional<MediaItem> AccountStore::item(FileId fileId)
{
    auto statement = m_db.prepare(u"SELECT "_s + mediaColumns + u" FROM media WHERE fileId = ?"_s);
    statement.bind(1, fileId);
    if (!statement.step())
        return std::nullopt;
    return readMedia(statement);
}

std::vector<MediaItem> AccountStore::items(const QList<FileId> &fileIds)
{
    std::vector<MediaItem> result;
    for (qsizetype start = 0; start < fileIds.size(); start += 500) {
        auto statement = m_db.prepare(u"SELECT "_s + mediaColumns + u" FROM media WHERE fileId IN ("_s +
                                      idList(fileIds.mid(start, 500)) + u')');
        while (statement.step())
            result.push_back(readMedia(statement));
    }
    return result;
}

std::optional<MediaItem> AccountStore::anyItem(FileId fileId)
{
    if (auto found = item(fileId))
        return found;
    auto statement = m_db.prepare(u"SELECT item FROM collectionMedia WHERE fileId = ?"_s);
    statement.bind(1, fileId);
    if (!statement.step())
        return std::nullopt;
    return mediaItemFromJson(QJsonDocument::fromJson(statement.text(0).toUtf8()).object());
}

void AccountStore::setFavorite(const QList<FileId> &fileIds, bool favorite)
{
    if (fileIds.isEmpty())
        return;
    m_db.run(u"UPDATE media SET isFavorite = ? WHERE fileId IN ("_s + idList(fileIds) + u')', {sqlValue(favorite)});
}

void AccountStore::removeItems(const QList<FileId> &fileIds)
{
    if (fileIds.isEmpty())
        return;
    m_db.transaction([&] {
        for (qsizetype start = 0; start < fileIds.size(); start += 500) {
            const auto ids = idList(fileIds.mid(start, 500));
            m_db.exec(u"DELETE FROM media WHERE fileId IN ("_s + ids + u')');
            m_db.exec(u"DELETE FROM albumItem WHERE fileId IN ("_s + ids + u')');
            m_db.exec(u"DELETE FROM placeItem WHERE fileId IN ("_s + ids + u')');
            m_db.exec(u"DELETE FROM tagItem WHERE fileId IN ("_s + ids + u')');
            m_db.exec(u"DELETE FROM personItem WHERE fileId IN ("_s + ids + u')');
        }
    });
}

QSet<FileId> AccountStore::favoriteIds()
{
    QSet<FileId> ids;
    auto statement = m_db.prepare(u"SELECT fileId FROM media WHERE isFavorite = 1"_s);
    while (statement.step())
        ids.insert(statement.int64(0));
    return ids;
}

QHash<FileId, AccountStore::ReconcileRow> AccountStore::reconcileRows(const QList<FileId> &fileIds)
{
    QHash<FileId, ReconcileRow> rows;
    for (qsizetype start = 0; start < fileIds.size(); start += 500) {
        auto statement = m_db.prepare(u"SELECT fileId, etag, path, isFavorite, place, caption FROM media WHERE fileId IN ("_s +
                                      idList(fileIds.mid(start, 500)) + u')');
        while (statement.step()) {
            rows.insert(statement.int64(0),
                        {statement.text(1), statement.text(2), statement.text(4), statement.text(5), statement.boolean(3)});
        }
    }
    return rows;
}

void AccountStore::updatePath(FileId fileId, const QString &path)
{
    m_db.run(u"UPDATE media SET path = ?, isArchived = ? WHERE fileId = ?"_s,
             {path, sqlValue(path.startsWith(u"/.archive/")), fileId});
}

// MARK: - Grid queries

QSet<QString> AccountStore::tablesFor(const MediaFilter &filter)
{
    // photographer: a ratings-and-flags filter follows the culling tags.
    if (!filter.cull.isEmpty() && filter.cull != u"all")
        return tablesFor(MediaFilter{filter.source, filter.kind, filter.favoritesOnly, {}, filter.key, filter.ids})
               | QSet<QString>{u"tagItem"_s, u"tag"_s};
    switch (filter.source) {
    case MediaFilter::Source::Album:
        return {u"media"_s, u"albumItem"_s, u"collectionMedia"_s, u"album"_s};
    case MediaFilter::Source::Place:
        return {u"media"_s, u"placeItem"_s, u"collectionMedia"_s};
    case MediaFilter::Source::Person:
        return {u"media"_s, u"personItem"_s, u"collectionMedia"_s};
    case MediaFilter::Source::Tag:
        return {u"media"_s, u"tagItem"_s, u"collectionMedia"_s};
    case MediaFilter::Source::Query: // Discover search chips
        return Discover::searchTables();
    default:
        return {u"media"_s};
    }
}

static const QString gridColumns =
    u"m.fileId, coalesce(m.capturedAt, m.modifiedAt), m.etag, m.mimeType, m.width, m.height, m.duration, m.kind, "
    u"m.isFavorite, m.livePhotoPeer IS NOT NULL AND m.kind = 'image', m.hasPreview"_s;

static GridItem readGrid(const Statement &s)
{
    GridItem item;
    item.fileId = s.int64(0);
    item.timestamp = s.real(1);
    item.etag = s.text(2);
    item.mimeType = s.text(3);
    item.width = s.integer(4);
    item.height = s.integer(5);
    item.duration = float(s.real(6));
    item.isVideo = s.text(7) == u"video";
    item.isFavorite = s.boolean(8);
    item.isLivePhoto = s.boolean(9);
    item.hasPreview = s.boolean(10);
    return item;
}

std::vector<GridItem> AccountStore::gridItems(const MediaFilter &filter)
{
    QStringList conditions;
    QList<SqlValue> args;
    switch (filter.kind) {
    case MediaFilter::Kind::Photos:
        conditions << u"m.kind = 'image'"_s;
        break;
    case MediaFilter::Kind::Videos:
        conditions << u"m.kind = 'video'"_s;
        break;
    case MediaFilter::Kind::All:
        break;
    }
    if (filter.favoritesOnly)
        conditions << u"m.isFavorite = 1"_s;
    // photographer: ratings and flags (Apple §15.2), a condition of the query so 100 000 photos stay fast.
    if (const auto cull = CullStore::condition(domain::CullFilter::fromString(filter.cull)); !cull.first.isEmpty()) {
        conditions << cull.first;
        args << cull.second;
    }
    // Discover: search with filter chips (SPEC §7.7).
    if (filter.source == MediaFilter::Source::Query)
        return Discover::searchItems(m_db, filter.key);

    std::vector<GridItem> result;
    // Collections may hold items that are not in the timeline index (someone else's shared album): those come from
    // `collectionMedia` and are appended in collection order.
    // Tags and people (discover) may hold files outside the timeline folders too: those come from `collectionMedia`.
    const bool label = filter.source == MediaFilter::Source::Person || filter.source == MediaFilter::Source::Tag;
    if (filter.source == MediaFilter::Source::Album || filter.source == MediaFilter::Source::Place || label) {
        const bool album = filter.source == MediaFilter::Source::Album;
        QString join = album ? u"albumItem ci"_s : u"placeItem ci"_s;
        QString keyColumn = album ? u"ci.albumId"_s : u"ci.place"_s;
        if (filter.source == MediaFilter::Source::Person) {
            join = u"(SELECT DISTINCT person, fileId FROM personItem) ci"_s;
            keyColumn = u"ci.person"_s;
        } else if (filter.source == MediaFilter::Source::Tag) {
            join = u"tagItem ci"_s;
            keyColumn = u"ci.tagId"_s;
        }
        QString where = keyColumn + u" = ?"_s;
        if (label)
            where += u" AND (m.fileId IS NULL OR m.isLivePhotoVideo = 0)"_s;
        auto statement = m_db.prepare(
            u"SELECT ci.fileId, m.fileId IS NOT NULL, "_s + gridColumns.mid(gridColumns.indexOf(u',') + 2) +
            u", c.item FROM "_s + join + u" LEFT JOIN media m ON m.fileId = ci.fileId "
            u"LEFT JOIN collectionMedia c ON c.fileId = ci.fileId WHERE "_s + where);
        if (filter.source == MediaFilter::Source::Tag)
            statement.bind(1, filter.key.toLongLong());
        else
            statement.bind(1, filter.key);
        while (statement.step()) {
            GridItem item;
            if (statement.boolean(1)) {
                item.fileId = statement.int64(0);
                item.timestamp = statement.real(2);
                item.etag = statement.text(3);
                item.mimeType = statement.text(4);
                item.width = statement.integer(5);
                item.height = statement.integer(6);
                item.duration = float(statement.real(7));
                item.isVideo = statement.text(8) == u"video";
                item.isFavorite = statement.boolean(9);
                item.isLivePhoto = statement.boolean(10);
                item.hasPreview = statement.boolean(11);
            } else if (!statement.isNull(12)) {
                const auto media = mediaItemFromJson(QJsonDocument::fromJson(statement.text(12).toUtf8()).object());
                item.fileId = media.fileId;
                item.timestamp = media.timestamp();
                item.etag = media.etag;
                item.mimeType = media.mimeType;
                item.width = media.width.value_or(0);
                item.height = media.height.value_or(0);
                item.duration = float(media.duration.value_or(0));
                item.isVideo = media.kind == MediaKind::Video;
                item.isFavorite = media.isFavorite;
                item.isLivePhoto = media.isLivePhoto();
                item.hasPreview = media.hasPreview;
                if (media.isCollectionChild())
                    item.collectionPath = media.path;
            } else {
                continue;
            }
            if (filter.kind == MediaFilter::Kind::Photos && item.isVideo)
                continue;
            if (filter.kind == MediaFilter::Kind::Videos && !item.isVideo)
                continue;
            if (filter.favoritesOnly && !item.isFavorite)
                continue;
            result.push_back(std::move(item));
        }
        std::sort(result.begin(), result.end(), [](const GridItem &a, const GridItem &b) {
            return a.timestamp != b.timestamp ? a.timestamp > b.timestamp : a.fileId > b.fileId;
        });
        return result;
    }

    QString from = u"media m"_s;
    switch (filter.source) {
    case MediaFilter::Source::Timeline:
        conditions << u"m.isLivePhotoVideo = 0"_s << u"m.isArchived = 0"_s;
        break;
    case MediaFilter::Source::Archive:
        conditions << u"m.isLivePhotoVideo = 0"_s << u"m.isArchived = 1"_s;
        break;
    case MediaFilter::Source::Folder: {
        conditions << u"m.isLivePhotoVideo = 0"_s << u"m.path LIKE ? ESCAPE '\\'"_s << u"m.path NOT LIKE ? ESCAPE '\\'"_s;
        QString folder = filter.key;
        if (!folder.endsWith(u'/'))
            folder += u'/';
        QString escaped = folder;
        escaped.replace(u"\\"_s, u"\\\\"_s).replace(u"%"_s, u"\\%"_s).replace(u"_"_s, u"\\_"_s);
        args << escaped + u'%' << escaped + u"%/%"_s;
        break;
    }
    case MediaFilter::Source::Search: {
        conditions << u"m.isLivePhotoVideo = 0"_s << u"m.isArchived = 0"_s;
        const auto terms = filter.key.simplified().split(u' ', Qt::SkipEmptyParts);
        QStringList long3, short2;
        for (const auto &term : terms) {
            if (term.size() >= 3)
                long3 << term;
            else
                short2 << term;
        }
        if (!long3.isEmpty()) {
            QStringList quoted;
            for (auto term : long3)
                quoted << u'"' + term.replace(u"\""_s, u"\"\""_s) + u'"';
            conditions << u"m.fileId IN (SELECT rowid FROM searchIndex WHERE searchIndex MATCH ?)"_s;
            args << quoted.join(u" AND "_s);
        }
        for (const auto &term : short2) {
            conditions << u"(m.name LIKE ? OR m.place LIKE ?)"_s;
            args << u'%' + term + u'%' << u'%' + term + u'%';
        }
        break;
    }
    case MediaFilter::Source::Ids:
        conditions << u"m.fileId IN ("_s + idList(filter.ids) + u')';
        break;
    case MediaFilter::Source::Region: {
        // Map (discover): the geotagged timeline items in a rectangle (uses `media_map`).
        conditions << u"m.isLivePhotoVideo = 0"_s << u"m.isArchived = 0"_s << u"m.latitude IS NOT NULL"_s
                   << u"m.longitude IS NOT NULL"_s << u"NOT (m.latitude = 0 AND m.longitude = 0)"_s;
        const auto parts = filter.key.split(u',');
        bool ok = parts.size() == 4;
        double v[4] = {0, 0, 0, 0};
        for (int i = 0; ok && i < 4; ++i)
            v[i] = parts[i].toDouble(&ok);
        if (!ok)
            return result;
        conditions << u"m.latitude >= ? AND m.latitude <= ?"_s;
        args << v[0] << v[2];
        if (v[1] > v[3]) // across the antimeridian
            conditions << u"(m.longitude >= ? OR m.longitude <= ?)"_s;
        else
            conditions << u"m.longitude >= ? AND m.longitude <= ?"_s;
        args << v[1] << v[3];
        break;
    }
    case MediaFilter::Source::Recent: {
        // Servers before Nextcloud 2x report no upload time for older files: their modification time stands in.
        conditions << u"m.isLivePhotoVideo = 0"_s << u"m.isArchived = 0"_s
                   << u"coalesce(m.uploadedAt, m.modifiedAt) >= ?"_s;
        const int days = filter.key.toInt() > 0 ? filter.key.toInt() : 30;
        args << double(QDateTime::currentSecsSinceEpoch() - qint64(days) * 86400);
        break;
    }
    default:
        break;
    }
    QString sql = u"SELECT "_s + gridColumns + u" FROM "_s + from;
    if (!conditions.isEmpty())
        sql += u" WHERE "_s + conditions.join(u" AND "_s);
    sql += filter.source == MediaFilter::Source::Recent
               ? u" ORDER BY coalesce(m.uploadedAt, m.modifiedAt) DESC, m.fileId DESC"_s
               : u" ORDER BY coalesce(m.capturedAt, m.modifiedAt) DESC, m.fileId DESC"_s;
    auto statement = m_db.prepare(sql);
    statement.bindAll(args);
    while (statement.step())
        result.push_back(readGrid(statement));
    return result;
}

QString AccountStore::blurhash(FileId fileId)
{
    return m_db.scalar(u"SELECT blurhash FROM media WHERE fileId = ?"_s, {fileId}).value_or(QVariant()).toString();
}

// MARK: - Collections

static QString collaboratorsJson(const QList<Collaborator> &collaborators)
{
    QJsonArray array;
    for (const auto &c : collaborators)
        array.append(QJsonObject{{u"id"_s, c.id}, {u"label"_s, c.label}, {u"type"_s, int(c.type)}});
    return QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact));
}

static QList<Collaborator> collaboratorsFromJson(const QString &json)
{
    QList<Collaborator> result;
    for (const auto &value : QJsonDocument::fromJson(json.toUtf8()).array()) {
        const auto o = value.toObject();
        result.append({o[u"id"].toString(), o[u"label"].toString(), Collaborator::Kind(o[u"type"].toInt())});
    }
    return result;
}

void AccountStore::replaceAlbums(AlbumKind kind, const std::vector<Album> &albums)
{
    const double now = double(QDateTime::currentSecsSinceEpoch());
    m_db.transaction([&] {
        QStringList keep;
        auto statement = m_db.prepare(
            u"INSERT INTO album(id, kind, name, title, ownerId, ownerDisplayName, location, albumDescription, coverFileId, "
            u"lastPhotoFileId, itemCount, dateStart, dateEnd, filters, collaborators, serverAlbumId, lastModified, fetchedAt) "
            u"VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?) ON CONFLICT(id) DO UPDATE SET title=excluded.title, "
            u"ownerId=excluded.ownerId, ownerDisplayName=excluded.ownerDisplayName, location=excluded.location, "
            u"albumDescription=excluded.albumDescription, coverFileId=excluded.coverFileId, "
            u"lastPhotoFileId=excluded.lastPhotoFileId, itemCount=excluded.itemCount, dateStart=excluded.dateStart, "
            u"dateEnd=excluded.dateEnd, filters=excluded.filters, collaborators=excluded.collaborators, "
            u"serverAlbumId=excluded.serverAlbumId, lastModified=excluded.lastModified, fetchedAt=excluded.fetchedAt"_s);
        for (const auto &album : albums) {
            keep << album.id();
            statement.reset();
            statement.bindAll({album.id(), toString(album.kind), album.name, album.title, sqlNullable(album.ownerId),
                               sqlNullable(album.ownerDisplayName), album.location, album.description,
                               sqlValue(album.coverFileId), sqlValue(album.lastPhotoFileId), album.itemCount,
                               sqlValue(album.dateStart), sqlValue(album.dateEnd),
                               album.filters.isEmpty() ? SqlValue(nullptr)
                                                       : SqlValue(QString::fromUtf8(QJsonDocument(album.filters.json)
                                                                                        .toJson(QJsonDocument::Compact))),
                               collaboratorsJson(album.collaborators), sqlValue(album.serverAlbumId),
                               sqlValue(album.lastModified), now});
            statement.run();
        }
        auto existing = m_db.prepare(u"SELECT id FROM album WHERE kind = ?"_s);
        existing.bind(1, toString(kind));
        QStringList gone;
        while (existing.step()) {
            if (!keep.contains(existing.text(0)))
                gone << existing.text(0);
        }
        for (const auto &id : gone)
            m_db.run(u"DELETE FROM album WHERE id = ?"_s, {id});
    });
}

static Album readAlbum(const Statement &s)
{
    Album album;
    album.kind = albumKindFromString(s.text(1));
    album.name = s.text(2);
    album.title = s.text(3);
    album.ownerId = s.text(4);
    album.ownerDisplayName = s.text(5);
    album.location = s.text(6);
    album.description = s.text(7);
    album.coverFileId = s.optInt64(8);
    album.lastPhotoFileId = s.optInt64(9);
    album.itemCount = s.integer(10);
    album.dateStart = s.optReal(11);
    album.dateEnd = s.optReal(12);
    album.filters.json = QJsonDocument::fromJson(s.text(13).toUtf8()).object();
    album.collaborators = collaboratorsFromJson(s.text(14));
    album.serverAlbumId = s.optInt(15);
    album.lastModified = s.optReal(16);
    album.publicToken = s.text(17);
    return album;
}

static const QString albumColumns =
    u"id, kind, name, title, ownerId, ownerDisplayName, location, albumDescription, coverFileId, lastPhotoFileId, "
    u"itemCount, dateStart, dateEnd, filters, collaborators, serverAlbumId, lastModified, publicToken"_s;

std::vector<Album> AccountStore::albums(std::optional<AlbumKind> kind)
{
    std::vector<Album> result;
    QString sql = u"SELECT "_s + albumColumns + u" FROM album"_s;
    if (kind)
        sql += u" WHERE kind = ?"_s;
    sql += u" ORDER BY coalesce(lastModified, dateEnd, 0) DESC, title COLLATE NOCASE"_s;
    auto statement = m_db.prepare(sql);
    if (kind)
        statement.bind(1, toString(*kind));
    while (statement.step())
        result.push_back(readAlbum(statement));
    return result;
}

std::optional<Album> AccountStore::album(const QString &albumId)
{
    auto statement = m_db.prepare(u"SELECT "_s + albumColumns + u" FROM album WHERE id = ?"_s);
    statement.bind(1, albumId);
    if (!statement.step())
        return std::nullopt;
    return readAlbum(statement);
}

void AccountStore::upsertCollectionMedia(const MediaItem &item)
{
    m_db.run(u"INSERT OR REPLACE INTO collectionMedia(fileId, item) VALUES (?, ?)"_s,
             {item.fileId, QString::fromUtf8(QJsonDocument(mediaItemToJson(item)).toJson(QJsonDocument::Compact))});
}

void AccountStore::replaceAlbumContent(const QString &albumId, const std::vector<AlbumChild> &children)
{
    m_db.transaction([&] {
        m_db.run(u"DELETE FROM albumItem WHERE albumId = ?"_s, {albumId});
        addAlbumItems(albumId, children);
        m_db.run(u"UPDATE album SET contentFetchedAt = ?, itemCount = ? WHERE id = ?"_s,
                 {double(QDateTime::currentSecsSinceEpoch()), qint64(children.size()), albumId});
    });
}

void AccountStore::addAlbumItems(const QString &albumId, const std::vector<AlbumChild> &children)
{
    m_db.transaction([&] {
        auto insert = m_db.prepare(u"INSERT OR REPLACE INTO albumItem(albumId, fileId, childName, origin, ownerPath, position) "
                                   u"VALUES (?,?,?,?,?,?)"_s);
        int position = 0;
        for (const auto &child : children) {
            insert.reset();
            insert.bindAll({albumId, child.item.fileId, child.childName, sqlNullable(child.origin),
                            sqlNullable(child.ownerPath), position++});
            insert.run();
            // Keep a copy of items the timeline index does not have (other people's photos, other folders).
            const bool indexed =
                m_db.scalar(u"SELECT 1 FROM media WHERE fileId = ?"_s, {child.item.fileId}).has_value();
            if (!indexed)
                upsertCollectionMedia(child.item);
        }
    });
}

void AccountStore::removeAlbumItems(const QString &albumId, const QList<FileId> &fileIds)
{
    if (fileIds.isEmpty())
        return;
    m_db.run(u"DELETE FROM albumItem WHERE albumId = ? AND fileId IN ("_s + idList(fileIds) + u')', {albumId});
}

void AccountStore::removeAlbum(const QString &albumId)
{
    m_db.run(u"DELETE FROM album WHERE id = ?"_s, {albumId});
}

std::optional<double> AccountStore::albumContentFetchedAt(const QString &albumId)
{
    const auto value = m_db.scalar(u"SELECT contentFetchedAt FROM album WHERE id = ?"_s, {albumId});
    return value ? std::optional(value->toDouble()) : std::nullopt;
}

QString AccountStore::albumChildName(const QString &albumId, FileId fileId)
{
    return m_db.scalar(u"SELECT childName FROM albumItem WHERE albumId = ? AND fileId = ?"_s, {albumId, fileId})
        .value_or(QVariant())
        .toString();
}

void AccountStore::replacePlaces(const std::vector<Place> &places)
{
    m_db.transaction([&] {
        QStringList keep;
        auto statement = m_db.prepare(u"INSERT INTO place(name, countryCode, itemCount, coverFileId) VALUES (?,?,?,?) "
                                      u"ON CONFLICT(name) DO UPDATE SET countryCode=excluded.countryCode, "
                                      u"itemCount=excluded.itemCount, coverFileId=excluded.coverFileId"_s);
        for (const auto &place : places) {
            keep << place.name;
            statement.reset();
            statement.bindAll({place.name, sqlNullable(place.countryCode), place.itemCount, sqlValue(place.coverFileId)});
            statement.run();
        }
        auto existing = m_db.prepare(u"SELECT name FROM place"_s);
        QStringList gone;
        while (existing.step()) {
            if (!keep.contains(existing.text(0)))
                gone << existing.text(0);
        }
        for (const auto &name : gone)
            m_db.run(u"DELETE FROM place WHERE name = ?"_s, {name});
    });
}

std::vector<Place> AccountStore::places()
{
    std::vector<Place> result;
    auto statement =
        m_db.prepare(u"SELECT name, countryCode, itemCount, coverFileId FROM place ORDER BY itemCount DESC, name"_s);
    while (statement.step())
        result.push_back({statement.text(0), statement.text(1), statement.integer(2), statement.optInt64(3)});
    return result;
}

void AccountStore::replacePlaceContent(const QString &place, const std::vector<MediaItem> &items)
{
    m_db.transaction([&] {
        m_db.run(u"DELETE FROM placeItem WHERE place = ?"_s, {place});
        // A place opened by its name (a link, the command palette) before the list of places was read, or one the
        // list does not have yet: the server has photos for it, so it is a place. Its row is what `placeItem` refers
        // to; the next list of places brings its country and cover, or removes it.
        if (!items.empty())
            m_db.run(u"INSERT OR IGNORE INTO place(name, itemCount, coverFileId) VALUES (?, ?, ?)"_s,
                     {place, qint64(items.size()), items.front().fileId});
        auto insert = m_db.prepare(u"INSERT OR IGNORE INTO placeItem(place, fileId) VALUES (?, ?)"_s);
        for (const auto &item : items) {
            insert.reset();
            insert.bindAll({place, item.fileId});
            insert.run();
            if (!m_db.scalar(u"SELECT 1 FROM media WHERE fileId = ?"_s, {item.fileId}))
                upsertCollectionMedia(item);
        }
    });
}

AccountStore::Summary AccountStore::summary()
{
    Summary summary;
    auto statement = m_db.prepare(
        u"SELECT sum(kind = 'image'), sum(kind = 'video'), sum(isFavorite) FROM media WHERE isLivePhotoVideo = 0 "
        u"AND isArchived = 0"_s);
    if (statement.step()) {
        summary.photos = statement.integer(0);
        summary.videos = statement.integer(1);
        summary.favorites = statement.integer(2);
    }
    return summary;
}

void AccountStore::noteViewed(FileId fileId)
{
    CacheImportanceStore(m_db).noteViewed(fileId); // d8-quality: with a count (Apple §18.2.1)
}

} // namespace ncp::store
