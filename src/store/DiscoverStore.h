// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Queries of the Discover features on the account database (SPEC-2026-11-27 §7.1 rows §7.8–§7.11): the geotagged items
// of the map, tags and people with their memberships (copied from the server by `LabelSync`), and folder statistics.
// Ported from photos-apple: PhotosStore/Queries/LibraryStore+Map.swift, PhotosStore/Sync/LabelStore.swift.

#pragma once

#include "AccountStore.h"
#include "domain/MapClusters.h"

#include <QRectF>
#include <QSet>

namespace ncp::store {

/// A tag as the store keeps it.
struct TagRow
{
    qint64 id = 0;
    QString name;
    bool isUserVisible = true;
    bool isUserAssignable = true;
    bool canAssign = true;
    /// Images with the tag, as the server counts them (`nc:files-assigned`); 0 for tags only known from the picker.
    int itemCount = 0;
    std::optional<FileId> coverFileId;
    QString color;
    bool operator==(const TagRow &) const = default;
};

/// A person (Recognize face cluster). Unnamed clusters are named by their numeric id.
struct PersonRow
{
    QString name;
    int itemCount = 0;
    std::optional<FileId> coverFileId;
    /// The face in the cover photo, in fractions (0–1) of the image.
    std::optional<QRectF> coverBox;
    bool isNamed() const;
    bool operator==(const PersonRow &) const = default;
};

/// One detection of a person: which photo it is in.
struct PersonMember
{
    qint64 detectionId = 0;
    QString childName;
    FileId fileId = 0;
    /// testdata: the face in the photo (0…1), stored in `personItem.box`.
    std::optional<QRectF> box;
};

/// What one photo belongs to, for the viewer's info panel: its albums, the people found in it, its tags (not the
/// culling tags: those are its rating and flag).
struct PhotoMemberships
{
    struct AlbumRef
    {
        QString id;
        QString title;
        bool operator==(const AlbumRef &) const = default;
    };
    struct TagRef
    {
        qint64 id = 0;
        QString name;
        QString color;
        bool operator==(const TagRef &) const = default;
    };
    std::vector<AlbumRef> albums;
    /// Named people first, then unnamed clusters (by their numeric id).
    std::vector<PersonRow> people;
    std::vector<TagRef> tags;
};

/// Items under a folder (recursively) in the index, and its newest photo.
struct FolderStats
{
    int count = 0;
    std::optional<FileId> coverFileId;
    QString coverEtag;
};

class DiscoverStore
{
public:
    explicit DiscoverStore(AccountStore &store)
        : m_db(store.db())
    {
    }

    // Map
    /// The visible geotagged items (what the timeline shows, with a usable coordinate), with their etag and MIME type
    /// for marker covers (parallel vectors).
    struct MapPoints
    {
        std::vector<domain::GeoPoint> points;
        QStringList etags;
        QStringList mimeTypes;
    };
    MapPoints mapPoints();
    /// The `key` of a region grid source (`MediaFilter::Source::Region`).
    static QString regionKey(const domain::GeoRegion &region);
    static std::optional<domain::GeoRegion> regionFromKey(const QString &key);

    // Tags
    /// Merges the tags in use (from `systemtags-assigned/image`): counts and covers of the listed ones; the others get a
    /// count of 0 and lose their members.
    void replaceTagsInUse(const std::vector<TagRow> &tags);
    /// Merges assignable tags (the picker's list) without touching counts. With `complete` (the server's whole list),
    /// unused tags it no longer has are removed.
    void mergeTags(const std::vector<TagRow> &tags, bool complete = false);
    std::vector<TagRow> tags(bool inUseOnly);
    QHash<qint64, int> storedTagCounts();
    /// Replaces a tag's members. Items not in the index come with `extraItems` and go to the collection media.
    void setTagMembers(qint64 tagId, const QSet<FileId> &fileIds, const std::vector<MediaItem> &extraItems = {});
    /// For each tag, how many of these files carry it.
    QHash<qint64, int> tagUsage(const QList<FileId> &fileIds);
    /// Which of these files carry a tag.
    QSet<FileId> tagMembersAmong(qint64 tagId, const QList<FileId> &fileIds);
    /// Which of these files are in the index (the others need collection media).
    QSet<FileId> indexedAmong(const QList<FileId> &fileIds);
    void addTagMember(qint64 tagId, FileId fileId);
    void removeTagMember(qint64 tagId, FileId fileId);

    // People
    void replacePeople(const std::vector<PersonRow> &people);
    std::vector<PersonRow> people();
    QHash<QString, int> storedPersonCounts();
    /// testdata: people whose photos were stored without any face box (before boxes were read): read again once.
    QSet<QString> peopleWithoutBoxes();
    void setPersonMembers(const QString &person, const std::vector<PersonMember> &members,
                          const std::vector<MediaItem> &extraItems = {});
    void renamePerson(const QString &from, const QString &to);

    // One photo
    /// Its albums, people and tags; each an indexed lookup by file id (cheap enough to run per photo shown).
    PhotoMemberships memberships(FileId fileId);

    // Folders
    FolderStats folderStats(const QString &folder);
    /// The names of the subfolders of a folder that hold indexed items (offline fallback of a listing), sorted.
    QStringList subfoldersFromIndex(const QString &folder);

private:
    void upsertCollectionMedia(const std::vector<MediaItem> &items);
    Database &m_db;
};

} // namespace ncp::store
