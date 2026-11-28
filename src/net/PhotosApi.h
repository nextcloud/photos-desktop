// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The Photos server API for one account (docs/reference/photos-server-api.md) and the parser from DAV responses to
// model values. Blocking; for worker threads. Ported from photos-apple: Photos/PhotosAPI.swift, Photos/MediaParser.swift.

#pragma once

#include "Client.h"
#include "model/Model.h"

namespace ncp::net {

namespace MediaParser {
std::optional<MediaItem> mediaItem(const dav::Resource &resource, const ServerConnection &connection);
std::optional<MediaItem> mediaItem(const dav::Resource &resource, FileId fileId, const QString &path);
std::optional<Album> album(const dav::Resource &resource, AlbumKind kind);
QList<Collaborator> collaborators(const dav::XmlNode *node);
std::optional<Place> place(const dav::Resource &resource);

/// A child of an album/place collection, named `<fileid>-<filename>`.
struct CollectionChild
{
    MediaItem item;
    QString childName;
    /// `user` or `filters` (smart-filter items can't be removed).
    QString origin;
    /// Path in the owner's files when the current user owns the file.
    QString ownerPath;
};
std::optional<CollectionChild> collectionChild(const dav::Resource &resource);
} // namespace MediaParser

class PhotosApi
{
public:
    PhotosApi(ServerConnection connection, CancelTokenPtr cancel = {});

    const ServerConnection &connection() const { return m_dav.connection(); }
    const DavClient &dav() const { return m_dav; }
    const OcsClient &ocs() const { return m_ocs; }

    enum class IndexOrder { CaptureTime, Modified };
    struct IndexPage
    {
        std::vector<MediaItem> items;
        std::optional<double> next;
    };
    /// One page of the media index, newest first, with keyset paging (SPEC §5.4.3). Items sharing the boundary second
    /// are fetched completely, so none is skipped.
    IndexPage indexPage(const QStringList &sourceFolders, const QStringList &mimeTypes,
                        const QList<dav::QName> &properties, IndexOrder order, std::optional<double> before,
                        int limit = 1000) const;
    /// Items modified or uploaded after a time (incremental sync).
    std::vector<MediaItem> changedItems(double since, const QStringList &sourceFolders, const QStringList &mimeTypes,
                                        const QList<dav::QName> &properties, std::optional<int> limit = {}) const;
    std::vector<MediaItem> items(const QList<FileId> &fileIds, const QList<dav::QName> &properties) const;
    /// Recursive ETag of a folder; throws NotFound when it does not exist.
    QString folderETag(const QString &path) const;
    QStringList nomediaFolders() const;
    std::optional<QString> currentPath(FileId fileId) const;
    /// The file ids of favourites below these folders (at most `limit`).
    QSet<FileId> favoriteIds(const QStringList &folders, const QStringList &mimeTypes, int limit, int *answered) const;

    // Albums
    QUrl albumsHomeUrl(AlbumKind kind) const;
    QUrl albumUrl(const Album &album) const;
    std::vector<Album> listAlbums(AlbumKind kind, bool extended) const;
    std::vector<MediaParser::CollectionChild> albumContent(const Album &album) const;
    void createAlbum(const QString &name, const QString &location = {}) const;
    void renameAlbum(const Album &album, const QString &newName) const;
    void deleteAlbum(const Album &album) const;
    void updateAlbum(const Album &album, std::optional<QString> location, std::optional<QString> description,
                     std::optional<FileId> cover) const;
    void setCollaborators(const Album &album, const QList<Collaborator> &collaborators) const;
    void addToAlbum(const Album &album, const QString &userPath) const;
    void removeFromAlbum(const Album &album, const QString &childName) const;

    // Places
    std::vector<Place> listPlaces(bool withCountry) const;
    std::vector<MediaParser::CollectionChild> placeContent(const QString &place) const;

    // File actions
    void setFavorite(const QString &userPath, bool favorite) const;
    void remove(const QString &userPath, const QString &ifMatch = {}) const;
    void move(const QString &userPath, const QString &destination, const QString &ifMatch = {}) const;

    // Config
    PhotosUserConfig userConfig() const;
    void setUserConfig(const QString &key, const QString &value) const;

    // Previews and downloads
    static QList<int> previewBuckets() { return {64, 256, 1024, 4096}; }
    QUrl previewUrl(FileId fileId, int size, const QString &etag = {}) const;
    QUrl publicPreviewUrl(FileId fileId, int size, const QString &token) const;
    QUrl directDownloadUrl(FileId fileId) const;

    static dav::Condition mimeCondition(const QStringList &mimeTypes);

private:
    DavClient m_dav;
    OcsClient m_ocs;
};

/// Reads the Photos web app's initial state (SPEC §5.3 step 2.2): `key → decoded JSON`.
namespace InitialStateScraper {
QHash<QString, QJsonValue> parse(const QString &html);
QHash<QString, QJsonValue> fetch(const ServerConnection &connection, const CancelTokenPtr &cancel = {});
} // namespace InitialStateScraper

} // namespace ncp::net
