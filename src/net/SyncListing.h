// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// memory-perf: what the targeted sync walk asks the server (Apple §22.4.2): every folder below a timeline root with its
// recursive ETag (one SEARCH for collections), and one folder's listing (PROPFIND Depth 1: resource type, ETag, file id,
// content type). Blocking, for the sync thread. Ported from photos-apple: PhotosNetworking (folders(below:),
// listFolder(_:)).

#pragma once

#include "Client.h"
#include "model/Model.h"

#include <optional>
#include <vector>

namespace ncp::net {

struct SyncFolderEntry
{
    /// User path (`/Photos/2024`), no trailing slash.
    QString path;
    bool isFolder = false;
    /// Without quotes; empty when the server sent none.
    QString etag;
    std::optional<FileId> fileId;
    QString mimeType;
};

struct SyncFolderListing
{
    /// The listed folder's own ETag (empty when unknown).
    QString etag;
    std::vector<SyncFolderEntry> children;
};

namespace SyncListing {

/// Every folder below `root` (not `root` itself) with its ETag. Throws NetworkError.
std::vector<SyncFolderEntry> foldersBelow(const DavClient &dav, const QString &root, int limit = 50'000);
/// The children of one folder. Throws NetworkError (NotFound when it is gone).
SyncFolderListing listFolder(const DavClient &dav, const QString &path);
/// Parses a Depth 1 answer for `path` (pure, for tests).
SyncFolderListing parseListing(const std::vector<dav::Resource> &resources, const ServerConnection &connection,
                               const QString &path);
/// Parses the folders of a SEARCH answer (pure, for tests).
std::vector<SyncFolderEntry> parseFolders(const std::vector<dav::Resource> &resources, const ServerConnection &connection,
                                          const QString &root);

} // namespace SyncListing
} // namespace ncp::net
