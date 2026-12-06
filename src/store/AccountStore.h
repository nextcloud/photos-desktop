// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The per-account SQLite database (SPEC §5.4.2): schema, migrations, and the queries of the index, collections and
// sync state. One instance per thread (each owns its own connection to the same file).
// Ported from photos-apple: PhotosStore/Database/AccountDatabase.swift, Queries/LibraryStore*.swift,
// Queries/CollectionStore.swift.

#pragma once

#include "Sqlite.h"
#include "model/Model.h"

#include <QJsonObject>

namespace ncp::store {

/// What a grid needs to lay out and badge a tile; light enough to hold 100 000 of them.
struct GridItem
{
    FileId fileId = 0;
    double timestamp = 0;
    QString etag;
    QString mimeType;
    qint32 width = 0;
    qint32 height = 0;
    float duration = 0;
    bool isVideo = false;
    bool isFavorite = false;
    bool isLivePhoto = false;
    bool hasPreview = true;
    /// For collection children that are not in the user's files: the DAV path, so previews and originals work.
    QString collectionPath;
    /// capture: a local photo that is not backed up yet (SPEC §7.17.5); its file id is negative and `collectionPath`
    /// is the local file. 0 for server items.
    enum class Backup : quint8 { None, NotBackedUp, Uploading, Failed };
    Backup backup = Backup::None;
};

/// Which items a grid shows.
struct MediaFilter
{
    /// `Query` (Discover search chips): `key` is a JSON array of `domain::SearchFilter`s.
    enum class Source {
        Timeline,
        Album,
        Place,
        Person,
        Tag,
        Folder,
        Archive,
        Search,
        Ids,
        // Map (discover): geotagged items in a rectangle, key `minLat,minLon,maxLat,maxLon` (DiscoverStore::regionKey).
        Region,
        Query,
        /// Recently Added: timeline items that reached the server in the last `recentDays` days, newest upload first
        /// (`uploadedAt`; the file's modification time when the server has no upload time). `key`: the days, else 30.
        Recent
    };
    enum class Kind { All, Photos, Videos };
    Source source = Source::Timeline;
    Kind kind = Kind::All;
    bool favoritesOnly = false;
    /// photographer: ratings and flags (`domain::CullFilter::fromString`, Apple §15.2); empty or "all" for none.
    QString cull;
    /// Album id, place name, person name, tag id, folder path, search text or region.
    QString key;
    QList<FileId> ids;
    bool operator==(const MediaFilter &) const = default;
};

QJsonObject mediaItemToJson(const MediaItem &item);
MediaItem mediaItemFromJson(const QJsonObject &json);

class AccountStore
{
public:
    explicit AccountStore(const QString &path, Database::Mode mode = Database::Mode::ReadWrite);

    Database &db() { return m_db; }
    QString path() const { return m_db.path(); }
    /// Creates or upgrades the schema. Run once, before other connections open the file.
    void migrate();
    static constexpr int schemaVersion = 12; // 2: backup ledger (D3); 3: offline selections; 4: edit recipes (D5); 5: smart albums
                                             // 6: photographer (culling marks, similar photos, Insights); 7: organize
                                             // 8: family decisions (delight-b); 9: camera make/model (create-finish)
                                             // 10: cache importance (d8-quality)
                                             // 11: targeted sync walk, smart offline (memory-perf)
                                             // 12: the manual upload queue, 5xx answers per outbox operation

    // Sync state (key/value)
    std::optional<QString> syncValue(const QString &key);
    void setSyncValue(const QString &key, const std::optional<QString> &value);
    std::optional<double> syncDouble(const QString &key);

    // Index
    void upsert(const std::vector<MediaItem> &items, const QSet<FileId> &skip = {});
    void deleteIndex();
    int count();
    std::optional<MediaItem> item(FileId fileId);
    std::vector<MediaItem> items(const QList<FileId> &fileIds);
    void setFavorite(const QList<FileId> &fileIds, bool favorite);
    void removeItems(const QList<FileId> &fileIds);
    QSet<FileId> favoriteIds();
    /// The rows a reconciliation compares: fileId → (etag, path, favourite, place, caption).
    struct ReconcileRow
    {
        QString etag, path, place, caption;
        bool favorite = false;
    };
    QHash<FileId, ReconcileRow> reconcileRows(const QList<FileId> &fileIds);
    void updatePath(FileId fileId, const QString &path);

    // Grid queries
    std::vector<GridItem> gridItems(const MediaFilter &filter);
    /// Tables a filter's result depends on (for change observation).
    static QSet<QString> tablesFor(const MediaFilter &filter);
    QString blurhash(FileId fileId);

    // Collections
    void replaceAlbums(AlbumKind kind, const std::vector<Album> &albums);
    std::vector<Album> albums(std::optional<AlbumKind> kind = {});
    std::optional<Album> album(const QString &albumId);
    struct AlbumChild
    {
        MediaItem item;
        QString childName;
        QString origin;
        QString ownerPath;
    };
    void replaceAlbumContent(const QString &albumId, const std::vector<AlbumChild> &children);
    void addAlbumItems(const QString &albumId, const std::vector<AlbumChild> &children);
    void removeAlbumItems(const QString &albumId, const QList<FileId> &fileIds);
    void removeAlbum(const QString &albumId);
    std::optional<double> albumContentFetchedAt(const QString &albumId);
    QString albumChildName(const QString &albumId, FileId fileId);

    void replacePlaces(const std::vector<Place> &places);
    std::vector<Place> places();
    void replacePlaceContent(const QString &place, const std::vector<MediaItem> &items);

    /// Items for an ad-hoc list (offline items, other collections): from the index or collection media.
    std::optional<MediaItem> anyItem(FileId fileId);

    // Counts
    struct Summary
    {
        int photos = 0, videos = 0, favorites = 0;
    };
    Summary summary();

    // Recently viewed (Apple §18.2.1)
    void noteViewed(FileId fileId);

private:
    void upsertCollectionMedia(const MediaItem &item);
    Database m_db;
};

} // namespace ncp::store
