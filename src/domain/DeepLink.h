// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Deep links (SPEC §4.8, Apple §4.8): what a `nextcloudphotos://` link, a web link of an account's server or a public
// album link opens. Pure parsing; no I/O.
// Ported from photos-apple: PhotosDomain/DeepLink.swift (DeepLink, IncomingLink) and
// PhotosNetworking/Photos/SharingAPI.swift (PublicAlbumAPI.parse).

#pragma once

#include "model/Model.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <QUrl>

#include <optional>

namespace ncp::domain {

/// A route of the app. The routes mirror the web app's (`/apps/photos/<route>`):
/// - `nextcloudphotos://<destination>` — `library`, `albums`, `memories`, … (the Apple app's destination names; the web
///   app's `timeline`, `thisday`, `sharedalbums`, `faces`, `shared`, `maps` are accepted too).
/// - `…/albums/<name>`, `…/sharedalbums/<name>`, `…/album/<name>`, `…/album/shared/<name>`, `…/album/own:<name>`
/// - `…/places/<name>`, `…/faces/<name>`, `…/tags/<name>`, `…/folders/<path>`
/// - `…/photo/<fileId>`, `…/search/<text>`, `…/memories/<id>`, `…/library/<fileId>`
struct DeepLink
{
    enum class Kind { Destination, Album, Photo, Place, Person, Tag, Folder, Search, Memory, Library };

    Kind kind = Kind::Destination;
    /// Destination name, album id (`own:<name>`, `shared:<name>`), place/person/tag name, folder path (`/Photos/2024`),
    /// search text or memory id.
    QString value;
    /// For `Photo` and `Library`.
    FileId fileId = 0;

    static inline const QString scheme = QStringLiteral("nextcloudphotos");

    static DeepLink destination(const QString &name) { return {Kind::Destination, name, 0}; }
    static DeepLink album(const QString &id) { return {Kind::Album, id, 0}; }
    static DeepLink photo(FileId id) { return {Kind::Photo, {}, id}; }
    static DeepLink place(const QString &name) { return {Kind::Place, name, 0}; }
    static DeepLink person(const QString &name) { return {Kind::Person, name, 0}; }
    static DeepLink tag(const QString &name) { return {Kind::Tag, name, 0}; }
    static DeepLink folder(const QString &path) { return {Kind::Folder, path, 0}; }
    static DeepLink search(const QString &text) { return {Kind::Search, text, 0}; }
    static DeepLink memory(const QString &id) { return {Kind::Memory, id, 0}; }
    static DeepLink library(FileId id) { return {Kind::Library, {}, id}; }

    /// A `nextcloudphotos://<route>` link without an account (a link with `user@` is not a plain link).
    static std::optional<DeepLink> fromUrl(const QString &url);
    /// A route as decoded path segments: `{"albums", "Trip"}`, `{"folders", "Photos", "2024"}`.
    static std::optional<DeepLink> fromRoute(const QStringList &parts);
    /// The compact form of `request()` (`"albums"`, `"album/own:Trip"`, `"photo/42"`).
    static std::optional<DeepLink> fromRequest(const QString &request);

    QString request() const;
    /// The route as the path segments of a link (the web app's names), e.g. `{"albums", "Trip"}`.
    QStringList routeSegments() const;
    /// `nextcloudphotos://<user>@<host>[:port][/<server path>]/<route>` for one account.
    QString url(const Account &account) const;

    /// Whether a `photo/<fileId>` link may open this item: only what the library shows anyway (not archived, not the
    /// video half of a Live Photo, nothing the app doesn't know).
    static bool mayOpen(const std::optional<MediaItem> &item);

    bool operator==(const DeepLink &) const = default;
};

/// A link from outside (another app, the command line, the clipboard) and what it means here (SPEC §4.8).
struct IncomingLink
{
    enum class Kind {
        /// Open the route in the account shown.
        Open,
        /// The route belongs to another logged-in account (several when a web link names a server with more of them).
        SwitchAccount,
        /// No account here matches; `account` names what the link asks for (`user@host` or the server).
        UnknownAccount,
        /// A public album link; needs no account.
        PublicAlbum
    };

    Kind kind = Kind::Open;
    DeepLink link;
    QStringList accountIds;
    QString account;
    QUrl serverUrl;
    QString token;

    /// - `nextcloudphotos://<route>` and `nextcloudphotos://<user>@<host>[:port][/<server path>]/<route>`
    /// - `https://<host>[/<server path>][/index.php]/apps/photos/<route>`, `…/apps/photos/public/<token>`
    static std::optional<IncomingLink> resolve(const QString &url, const QList<Account> &accounts,
                                               const QString &activeAccountId);

    /// Host and port, lower-cased (`cloud.example.com`, `localhost:8089`). The scheme is not compared.
    static QString serverName(const QUrl &url);

    bool operator==(const IncomingLink &) const = default;
};

namespace PublicLink {
/// `https://host[/path]/index.php/apps/photos/public/<token>` (or without `index.php`): the server and the token.
std::optional<std::pair<QUrl, QString>> parse(const QString &text);
/// The link the web app shows for a public album (SH-2).
QString url(const QString &serverUrl, const QString &token);
} // namespace PublicLink

/// Whether a link the server handed out (a share link, …) may be opened in the browser: http(s) and the host of the
/// account's server, nothing else (no `file:`, no app schemes, no other site).
bool isServerWebLink(const QUrl &link, const QString &serverUrl);

} // namespace ncp::domain
