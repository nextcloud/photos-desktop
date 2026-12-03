// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Album sharing on the wire (SPEC §7.6, docs/reference/server/photos-server-api.md §7): the sharee search for users and
// groups, and public albums read anonymously (`/remote.php/dav/photospublic/<token>`). Blocking; for worker threads.
// Ported from photos-apple: PhotosNetworking/OCS/FilesSharingAPI.swift (sharees, parseRecipients),
// PhotosNetworking/Photos/SharingAPI.swift (PublicAlbumAPI).

#pragma once

#include "Client.h"
#include "PhotosApi.h"
#include "model/Model.h"

namespace ncp::net {

/// A user or group found by the sharee search.
struct Sharee
{
    QString id;
    QString label;
    /// E-mail address or other detail the server shows under the name.
    QString detail;
    bool isGroup = false;
    Collaborator collaborator() const
    {
        return {id, label, isGroup ? Collaborator::Kind::Group : Collaborator::Kind::User};
    }
    bool operator==(const Sharee &) const = default;
};

namespace ShareeSearch {
/// `GET ocs/v2.php/apps/files_sharing/api/v1/sharees?itemType=file&lookup=false&search=…` for users and groups
/// (share types 0 and 1); the user is left out.
std::vector<Sharee> search(const OcsClient &ocs, const QString &term, int limit = 20);
/// Users and groups of `ocs.data` (`exact` matches first, each once).
std::vector<Sharee> parse(const QJsonValue &data, const QString &ownUserId);
} // namespace ShareeSearch

/// Read-only access to a public album link without an account (Apple SH-6): Basic auth with `<token>:`, as the web
/// app does, so the server neither asks for a login nor counts a failed one.
class PublicAlbumApi
{
public:
    PublicAlbumApi(const QUrl &serverUrl, QString token, CancelTokenPtr cancel = {});

    static ServerConnection connectionFor(const QUrl &serverUrl, const QString &token);
    const ServerConnection &connection() const { return m_dav.connection(); }
    QString token() const { return m_token; }
    QUrl albumUrl() const;

    Album album() const;
    std::vector<MediaParser::CollectionChild> content() const;
    /// The original of a child (streamable by GET).
    QUrl originalUrl(const QString &childName) const;
    void download(const QString &childName, const QString &file) const;

private:
    DavClient m_dav;
    QString m_token;
};

} // namespace ncp::net
