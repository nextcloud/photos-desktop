// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "SyncListing.h"

using namespace Qt::StringLiterals;

namespace ncp::net::SyncListing {

namespace p = dav::prop;

static QString normalized(QString path)
{
    while (path.size() > 1 && path.endsWith(u'/'))
        path.chop(1);
    return path.isEmpty() ? u"/"_s : path;
}

static SyncFolderEntry entry(const dav::Resource &resource, const QString &path)
{
    SyncFolderEntry result;
    result.path = path;
    result.isFolder = resource.isCollection();
    result.etag = resource.string(p::etag).value_or(QString()).remove(u'"');
    if (const auto id = resource.toInt64(p::fileId))
        result.fileId = *id;
    result.mimeType = resource.string(p::contentType).value_or(QString());
    return result;
}

SyncFolderListing parseListing(const std::vector<dav::Resource> &resources, const ServerConnection &connection, const QString &path)
{
    const QString own = normalized(path);
    SyncFolderListing listing;
    for (const auto &resource : resources) {
        const auto userPath = connection.userPath(resource.href);
        if (!userPath)
            continue;
        const QString childPath = normalized(*userPath);
        if (childPath == own) {
            listing.etag = resource.string(p::etag).value_or(QString()).remove(u'"');
            continue;
        }
        listing.children.push_back(entry(resource, childPath));
    }
    return listing;
}

std::vector<SyncFolderEntry> parseFolders(const std::vector<dav::Resource> &resources, const ServerConnection &connection,
                                          const QString &root)
{
    const QString own = normalized(root);
    std::vector<SyncFolderEntry> result;
    for (const auto &resource : resources) {
        const auto userPath = connection.userPath(resource.href);
        if (!userPath || !resource.isCollection())
            continue;
        const QString path = normalized(*userPath);
        if (path == own)
            continue;
        result.push_back(entry(resource, path));
    }
    return result;
}

std::vector<SyncFolderEntry> foldersBelow(const DavClient &dav, const QString &root, int limit)
{
    dav::Search search;
    search.select = {p::etag, p::fileId, p::resourceType};
    search.scopes = {{dav.connection().filesHref(root)}};
    search.condition = dav::Condition::isCollection();
    search.limit = limit;
    return parseFolders(dav.search(search), dav.connection(), root);
}

SyncFolderListing listFolder(const DavClient &dav, const QString &path)
{
    return parseListing(dav.propfind(dav.connection().filesUrl(path), 1, {p::resourceType, p::etag, p::fileId, p::contentType}),
                        dav.connection(), path);
}

} // namespace ncp::net::SyncListing
