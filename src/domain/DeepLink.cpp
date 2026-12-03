// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosDomain/DeepLink.swift.

#include "DeepLink.h"

#include <QHash>

using namespace Qt::StringLiterals;

namespace ncp::domain {

namespace {

QString decode(const QString &segment)
{
    return QUrl::fromPercentEncoding(segment.toUtf8());
}

/// Characters left as they are in a user name or a path segment of a generated link (RFC 3986 unreserved and
/// sub-delims; "/", "@", ":", "?" and "#" are always encoded, so a "/" inside a name stays part of the name).
QString encode(const QString &value)
{
    return QString::fromLatin1(QUrl::toPercentEncoding(value, "-._~!$&'()*+,;="));
}

/// The decoded, non-empty segments of an encoded path (an encoded "/" stays inside its segment).
QStringList segments(const QString &encodedPath)
{
    QStringList result;
    for (const auto &segment : encodedPath.split(u'/', Qt::SkipEmptyParts))
        result << decode(segment);
    return result;
}

/// A link split by hand: QUrl lower-cases the host, but a destination name in the host keeps its case
/// (`nextcloudphotos://onThisDay`).
struct RawLink
{
    QString scheme;
    std::optional<QString> user;
    QString hostPort;
    QStringList parts;
};

std::optional<RawLink> split(const QString &text)
{
    const QString s = text.trimmed();
    const auto separator = s.indexOf(u"://"_s);
    if (separator <= 0)
        return std::nullopt;
    RawLink link;
    link.scheme = s.left(separator).toLower();
    QString rest = s.mid(separator + 3);
    for (const QChar stop : {u'?', u'#'}) {
        const auto index = rest.indexOf(stop);
        if (index >= 0)
            rest = rest.left(index);
    }
    const auto slash = rest.indexOf(u'/');
    QString authority = slash < 0 ? rest : rest.left(slash);
    const QString path = slash < 0 ? QString() : rest.mid(slash);
    const auto at = authority.lastIndexOf(u'@');
    if (at >= 0) {
        link.user = decode(authority.left(at));
        authority = authority.mid(at + 1);
    }
    link.hostPort = decode(authority);
    link.parts = segments(path);
    return link;
}

const QHash<QString, QString> &aliases()
{
    // Route names of the web app that differ from the app's destination names.
    static const QHash<QString, QString> map{{u"timeline"_s, u"library"_s},     {u"thisday"_s, u"onThisDay"_s},
                                             {u"sharedalbums"_s, u"sharedAlbums"_s}, {u"faces"_s, u"people"_s},
                                             {u"shared"_s, u"sharedWithYou"_s},  {u"maps"_s, u"map"_s}};
    return map;
}

std::optional<FileId> positiveId(const QString &text)
{
    bool ok = false;
    const qint64 value = text.toLongLong(&ok);
    if (!ok || value <= 0)
        return std::nullopt;
    return value;
}

QStringList serverPath(const Account &account)
{
    return segments(QUrl(account.serverUrl).path(QUrl::FullyEncoded));
}

bool startsWith(const QStringList &parts, const QStringList &prefix)
{
    if (prefix.size() > parts.size())
        return false;
    for (qsizetype i = 0; i < prefix.size(); ++i) {
        if (parts[i] != prefix[i])
            return false;
    }
    return true;
}

} // namespace

// MARK: - DeepLink

std::optional<DeepLink> DeepLink::fromUrl(const QString &url)
{
    const auto raw = split(url);
    if (!raw || raw->scheme != scheme || raw->user || raw->hostPort.isEmpty())
        return std::nullopt;
    return fromRoute(QStringList{raw->hostPort} + raw->parts);
}

std::optional<DeepLink> DeepLink::fromRequest(const QString &request)
{
    // Leading "/" are skipped, as Swift's split omits empty pieces.
    QString text = request;
    while (text.startsWith(u'/'))
        text.remove(0, 1);
    if (text.isEmpty())
        return std::nullopt;
    const auto slash = text.indexOf(u'/');
    const QString head = slash < 0 ? text : text.left(slash);
    const QString rest = slash < 0 ? QString() : text.mid(slash + 1);
    // The rest is one name or path, which may contain "/".
    if (head == u"place")
        return rest.isEmpty() ? std::nullopt : std::optional(place(rest));
    if (head == u"person")
        return rest.isEmpty() ? std::nullopt : std::optional(person(rest));
    if (head == u"tag")
        return rest.isEmpty() ? std::nullopt : std::optional(tag(rest));
    if (head == u"folder")
        return folder(u'/' + rest);
    if (head == u"search")
        return search(rest);
    return fromRoute(rest.isEmpty() ? QStringList{head} : QStringList{head, rest});
}

std::optional<DeepLink> DeepLink::fromRoute(const QStringList &parts)
{
    if (parts.isEmpty())
        return std::nullopt;
    const QString head = parts.first().toLower();
    const QStringList rest = parts.mid(1);
    const QString joined = rest.join(u'/');
    if (head == u"album") {
        if (rest.isEmpty())
            return std::nullopt;
        const QString &first = rest.first();
        QString id;
        if (rest.size() == 1)
            id = first.startsWith(u"own:") || first.startsWith(u"shared:") ? first : u"own:"_s + first;
        else if (first == u"shared")
            id = u"shared:"_s + rest.mid(1).join(u'/');
        else
            id = u"own:"_s + joined;
        if (id.size() <= id.indexOf(u':') + 1)
            return std::nullopt;
        return album(id);
    }
    if (head == u"albums" && !rest.isEmpty())
        return album(u"own:"_s + joined);
    if (head == u"sharedalbums" && !rest.isEmpty())
        return album(u"shared:"_s + joined);
    if (head == u"places" && !rest.isEmpty())
        return place(joined);
    if (head == u"faces" && !rest.isEmpty())
        return rest == QStringList{u"unassigned"_s} ? destination(u"people"_s) : person(joined);
    if (head == u"tags" && !rest.isEmpty())
        return tag(joined);
    if (head == u"folders" && !rest.isEmpty())
        return folder(u'/' + joined);
    if (head == u"shared")
        return destination(u"sharedWithYou"_s); // a shared folder's path is the sharer's
    if (head == u"search")
        return joined.isEmpty() ? destination(u"search"_s) : search(joined);
    if (head == u"photo") {
        if (rest.size() != 1)
            return std::nullopt;
        const auto id = positiveId(rest.first());
        return id ? std::optional(photo(*id)) : std::nullopt;
    }
    if (head == u"memories" && !rest.isEmpty())
        return memory(joined);
    if (head == u"library" || head == u"timeline") {
        if (rest.isEmpty())
            return destination(u"library"_s);
        if (rest.size() != 1)
            return std::nullopt;
        const auto id = positiveId(rest.first());
        return id ? std::optional(library(*id)) : std::nullopt;
    }
    if (!rest.isEmpty())
        return std::nullopt;
    // The case of the app's own destination names is kept (`onThisDay`).
    return destination(aliases().value(head, parts.first()));
}

QString DeepLink::request() const
{
    switch (kind) {
    case Kind::Destination:
        return value;
    case Kind::Album:
        return u"album/"_s + value;
    case Kind::Photo:
        return u"photo/"_s + QString::number(fileId);
    case Kind::Place:
        return u"place/"_s + value;
    case Kind::Person:
        return u"person/"_s + value;
    case Kind::Tag:
        return u"tag/"_s + value;
    case Kind::Folder: {
        QString path = value;
        while (path.startsWith(u'/'))
            path.remove(0, 1);
        return u"folder/"_s + path;
    }
    case Kind::Search:
        return u"search/"_s + value;
    case Kind::Memory:
        return u"memories/"_s + value;
    case Kind::Library:
        return u"library/"_s + QString::number(fileId);
    }
    return {};
}

QStringList DeepLink::routeSegments() const
{
    switch (kind) {
    case Kind::Destination:
        return {value};
    case Kind::Album: {
        const QString name = value.mid(value.indexOf(u':') + 1);
        return {value.startsWith(u"shared:") ? u"sharedalbums"_s : u"albums"_s, name};
    }
    case Kind::Photo:
        return {u"photo"_s, QString::number(fileId)};
    case Kind::Place:
        return {u"places"_s, value};
    case Kind::Person:
        return {u"faces"_s, value};
    case Kind::Tag:
        return {u"tags"_s, value};
    case Kind::Folder:
        return QStringList{u"folders"_s} + value.split(u'/', Qt::SkipEmptyParts);
    case Kind::Search:
        return {u"search"_s, value};
    case Kind::Memory:
        return {u"memories"_s, value};
    case Kind::Library:
        return {u"library"_s, QString::number(fileId)};
    }
    return {};
}

QString DeepLink::url(const Account &account) const
{
    const QUrl server(account.serverUrl);
    QString result = scheme + u"://"_s + encode(account.userId) + u'@' + server.host();
    if (server.port() > 0)
        result += u':' + QString::number(server.port());
    QStringList encoded;
    // Each segment on its own: a "/" inside a name stays part of the name.
    for (const auto &segment : serverPath(account) + routeSegments())
        encoded << encode(segment);
    return result + u'/' + encoded.join(u'/');
}

bool DeepLink::mayOpen(const std::optional<MediaItem> &item)
{
    return item && !item->isArchived && !item->isLivePhotoVideo;
}

// MARK: - IncomingLink

QString IncomingLink::serverName(const QUrl &url)
{
    const QString host = url.host().toLower();
    return url.port() >= 0 ? host + u':' + QString::number(url.port()) : host;
}

std::optional<IncomingLink> IncomingLink::resolve(const QString &text, const QList<Account> &accounts,
                                                  const QString &activeAccountId)
{
    const auto raw = split(text);
    if (!raw)
        return std::nullopt;

    if (raw->scheme == DeepLink::scheme) {
        if (!raw->user) {
            const auto link = DeepLink::fromUrl(text);
            if (!link)
                return std::nullopt;
            return IncomingLink{Kind::Open, *link, {}, {}, {}, {}};
        }
        const QString user = *raw->user;
        const QString host = raw->hostPort.toLower();
        // The account whose user and server match; of two on the same host, the one with the longer server path.
        const Account *best = nullptr;
        for (const auto &account : accounts) {
            if ((account.userId != user && account.loginName != user) || serverName(QUrl(account.serverUrl)) != host ||
                !startsWith(raw->parts, serverPath(account)))
                continue;
            if (!best || serverPath(account).size() > serverPath(*best).size())
                best = &account;
        }
        if (!best)
            return IncomingLink{Kind::UnknownAccount, {}, {}, user + u'@' + host, {}, {}};
        const QStringList route = raw->parts.mid(serverPath(*best).size());
        const auto link = route.isEmpty() ? std::optional(DeepLink::destination(u"library"_s)) : DeepLink::fromRoute(route);
        if (!link)
            return std::nullopt;
        if (best->id() == activeAccountId)
            return IncomingLink{Kind::Open, *link, {}, {}, {}, {}};
        return IncomingLink{Kind::SwitchAccount, *link, {best->id()}, {}, {}, {}};
    }

    if (raw->scheme != u"https" && raw->scheme != u"http")
        return std::nullopt;
    const QUrl url(text.trimmed());
    if (!url.isValid())
        return std::nullopt;
    const QStringList parts = segments(url.path(QUrl::FullyEncoded));
    qsizetype index = -1;
    for (qsizetype i = 0; i + 1 < parts.size(); ++i) {
        if (parts[i] == u"apps" && parts[i + 1] == u"photos") {
            index = i;
            break;
        }
    }
    if (index < 0)
        return std::nullopt;
    QStringList base = parts.mid(0, index);
    if (!base.isEmpty() && base.last() == u"index.php")
        base.removeLast();
    const QStringList route = parts.mid(index + 2);
    if (!route.isEmpty() && route.first() == u"public") {
        if (route.size() < 2 || route[1].isEmpty())
            return std::nullopt;
        QUrl server;
        server.setScheme(url.scheme());
        server.setHost(url.host());
        server.setPort(url.port());
        QStringList encoded;
        for (const auto &segment : base)
            encoded << encode(segment);
        if (!encoded.isEmpty())
            server.setPath(u'/' + encoded.join(u'/'), QUrl::TolerantMode);
        return IncomingLink{Kind::PublicAlbum, {}, {}, {}, server, route[1]};
    }
    const QString host = serverName(url);
    QStringList matches;
    for (const auto &account : accounts) {
        if (serverName(QUrl(account.serverUrl)) == host && serverPath(account) == base)
            matches << account.id();
    }
    if (matches.isEmpty())
        return IncomingLink{Kind::UnknownAccount, {}, {}, (QStringList{host} + base).join(u'/'), {}, {}};
    // The web app's start page is the timeline.
    const auto link = route.isEmpty() ? std::optional(DeepLink::destination(u"library"_s)) : DeepLink::fromRoute(route);
    if (!link)
        return std::nullopt;
    if (!activeAccountId.isEmpty() && matches.contains(activeAccountId))
        return IncomingLink{Kind::Open, *link, {}, {}, {}, {}};
    return IncomingLink{Kind::SwitchAccount, *link, matches, {}, {}, {}};
}

// MARK: - Public links

namespace PublicLink {

std::optional<std::pair<QUrl, QString>> parse(const QString &text)
{
    const auto resolved = IncomingLink::resolve(text, {}, {});
    if (!resolved || resolved->kind != IncomingLink::Kind::PublicAlbum)
        return std::nullopt;
    return std::pair{resolved->serverUrl, resolved->token};
}

QString url(const QString &serverUrl, const QString &token)
{
    QString base = serverUrl;
    while (base.endsWith(u'/'))
        base.chop(1);
    return base + u"/index.php/apps/photos/public/"_s + token;
}

} // namespace PublicLink

bool isServerWebLink(const QUrl &link, const QString &serverUrl)
{
    const QUrl server(serverUrl);
    const QString scheme = link.scheme().toLower();
    return link.isValid() && (scheme == u"https" || scheme == u"http") && !link.host().isEmpty() &&
           link.host().compare(server.host(), Qt::CaseInsensitive) == 0;
}

} // namespace ncp::domain
