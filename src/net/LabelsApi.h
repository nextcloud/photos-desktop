// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The server APIs of the Discover features (docs/reference/server/photos-server-api.md §8, §13, §15): people
// (Recognize), system tags, and folder listings. Blocking; for worker threads. Ported from photos-apple:
// PhotosNetworking/Photos/DiscoverAPI.swift, LabelsAPI.swift, FolderListing.swift.

#pragma once

#include "Client.h"
#include "model/Model.h"

#include <QRectF>

namespace ncp::net {

/// A person (Recognize face cluster) as the server lists it.
struct PersonInfo
{
    /// The cluster's title, or its numeric id when untitled.
    QString name;
    int itemCount = 0;
    std::optional<FileId> coverFileId;
    /// The face in the cover photo, in fractions (0–1) of the image.
    std::optional<QRectF> coverBox;
    bool operator==(const PersonInfo &) const = default;
};

/// One photo of a person: a face detection, addressed as `<detectionId>-<filename>` (never by the bare name).
struct PersonPhoto
{
    qint64 detectionId = 0;
    QString childName;
    MediaItem item;
    /// testdata: the face in the photo (0…1, origin top left) from `nc:face-detections`; Through the Years and the
    /// films' camera need it.
    std::optional<QRectF> box;
};

/// A system tag as the server lists it.
struct TagInfo
{
    qint64 id = 0;
    QString name;
    bool isUserVisible = true;
    bool isUserAssignable = true;
    bool canAssign = true;
    /// `nc:files-assigned` (images in the user's files, for the in-use listing).
    int itemCount = 0;
    std::optional<FileId> coverFileId;
    QString color;
    bool operator==(const TagInfo &) const = default;
};

/// A subfolder in a folder listing.
struct FolderEntry
{
    /// Below the user's files root (`/Photos/2024`).
    QString path;
    QString name;
    FileId fileId = 0;
    QString etag;
    bool operator==(const FolderEntry &) const = default;
};

namespace LabelsParser {
/// A face cluster of `recognize/<uid>/faces/` (collections only).
std::optional<PersonInfo> person(const dav::Resource &resource);
/// A child of a person's collection, with the user path from `nc:realpath` (`/<uid>/files/<path>`).
std::optional<PersonPhoto> personPhoto(const dav::Resource &resource, const ServerConnection &connection);
std::optional<TagInfo> tag(const dav::Resource &resource);
/// The id of a tag created with POST, from its `Content-Location` (`…/systemtags/<id>`).
std::optional<qint64> createdTagId(const QByteArray &contentLocation);
/// Subfolders of a Depth-1 listing: hidden folders, the listed folder itself and `.nomedia` folders are left out.
std::vector<FolderEntry> subfolders(const std::vector<dav::Resource> &resources, const ServerConnection &connection,
                                    const QString &folder, const QStringList &nomediaPaths);
} // namespace LabelsParser

class LabelsApi
{
public:
    LabelsApi(ServerConnection connection, CancelTokenPtr cancel = {});

    // People (Recognize). An empty key sends none (servers whose admin turned the key off).
    std::vector<PersonInfo> people(const QString &key) const;
    std::vector<PersonPhoto> personPhotos(const QString &name, const QString &key) const;
    void renamePerson(const QString &name, const QString &newName, const QString &key) const;
    /// The Recognize API key: the companion endpoint when the server has it, else the Photos page's initial state.
    QString fetchRecognizeKey(bool companionApi) const;

    // System tags
    /// Tags used on images in the user's files, most used first.
    std::vector<TagInfo> tagsInUse() const;
    /// Every tag the user can see and assign (the tag picker).
    std::vector<TagInfo> assignableTags() const;
    /// The files of a tag (any type, any folder): full media items for the index's gaps.
    std::vector<MediaItem> tagContent(qint64 tagId) const;
    QSet<FileId> tagMemberIds(qint64 tagId) const;
    /// 409 (already assigned) counts as done.
    void assignTag(const TagInfo &tag, FileId fileId) const;
    /// 404 (not assigned) counts as done.
    void unassignTag(qint64 tagId, FileId fileId) const;
    /// Creates a tag; an existing tag of the same name (409) is returned instead when it can be assigned.
    TagInfo createTag(const QString &name) const;

    // Folders
    std::vector<FolderEntry> subfolders(const QString &folder, const QStringList &nomediaPaths) const;

private:
    Request recognizeRequest(const QByteArray &method, const QUrl &url, const QString &key) const;
    std::vector<dav::Resource> recognizePropfind(const QString &path, const QList<dav::QName> &properties,
                                                 const QString &key) const;
    DavClient m_dav;
    OcsClient m_ocs;
    CancelTokenPtr m_cancel;
};

} // namespace ncp::net
