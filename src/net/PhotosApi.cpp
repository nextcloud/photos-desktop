// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "PhotosApi.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <cmath>

using namespace Qt::StringLiterals;

namespace ncp::net {

namespace p = dav::prop;

namespace MediaParser {

static std::pair<std::optional<int>, std::optional<int>> dimensions(const dav::XmlNode *node)
{
    if (!node)
        return {};
    auto read = [&](const char16_t *name) -> std::optional<int> {
        const auto *child = node->child(QString::fromUtf16(name));
        if (!child)
            return std::nullopt;
        bool ok = false;
        const double v = child->value.toDouble(&ok);
        return ok ? std::optional<int>(int(v)) : std::nullopt;
    };
    return {read(u"width"), read(u"height")};
}

struct Gps
{
    double latitude, longitude;
    std::optional<double> altitude;
};

static std::optional<Gps> coordinates(const dav::XmlNode *node)
{
    if (!node)
        return std::nullopt;
    bool okLat = false, okLon = false;
    const auto *lat = node->child(u"latitude"_s);
    const auto *lon = node->child(u"longitude"_s);
    if (!lat || !lon)
        return std::nullopt;
    const double la = lat->value.toDouble(&okLat);
    const double lo = lon->value.toDouble(&okLon);
    if (!okLat || !okLon || !std::isfinite(la) || !std::isfinite(lo) || (la == 0 && lo == 0))
        return std::nullopt;
    Gps gps{la, lo, std::nullopt};
    if (const auto *alt = node->child(u"altitude"_s)) {
        bool ok = false;
        const double a = alt->value.toDouble(&ok);
        if (ok)
            gps.altitude = a;
    }
    return gps;
}

std::optional<MediaItem> mediaItem(const dav::Resource &resource, const ServerConnection &connection)
{
    if (resource.isCollection())
        return std::nullopt;
    const auto fileId = resource.toInt64(p::fileId);
    if (!fileId)
        return std::nullopt;
    const auto path = connection.userPath(resource.href);
    if (!path)
        return std::nullopt;
    return mediaItem(resource, *fileId, *path);
}

std::optional<MediaItem> mediaItem(const dav::Resource &resource, FileId fileId, const QString &path)
{
    const QString mime = resource.string(p::contentType).value_or(QString());
    const auto kind = MimeTypes::kindOf(mime);
    if (!kind)
        return std::nullopt;
    MediaItem item;
    item.fileId = fileId;
    item.path = path;
    item.name = resource.string(p::fileName).value_or(path.section(u'/', -1));
    item.mimeType = mime;
    item.kind = *kind;
    QString etag = resource.string(p::etag).value_or(QString());
    etag.remove(u'"');
    item.etag = etag;
    item.size = resource.toInt64(p::size).value_or(resource.toInt64(p::contentLength).value_or(0));
    item.modifiedAt = resource.httpDate(p::lastModified).value_or(0);
    if (const auto uploaded = resource.toDouble(p::uploadTime); uploaded && *uploaded > 0)
        item.uploadedAt = uploaded;
    item.capturedAt = resource.toDouble(p::metadataOriginalDateTime);
    const auto [width, height] = dimensions(resource.node(p::metadataSize));
    item.width = width;
    item.height = height;
    if (const auto gps = coordinates(resource.node(p::metadataGps))) {
        item.latitude = gps->latitude;
        item.longitude = gps->longitude;
        item.altitude = gps->altitude;
    }
    item.place = resource.string(p::metadataPlace).value_or(QString());
    item.placeCountry = resource.string(p::metadataPlaceCountry).value_or(QString());
    item.isFavorite = resource.toBool(p::favorite).value_or(false);
    item.permissions.raw = resource.string(p::permissions).value_or(QString());
    item.mountType = resource.string(p::mountType).value_or(QString());
    item.ownerId = resource.string(p::ownerId).value_or(QString());
    item.ownerDisplayName = resource.string(p::ownerDisplayName).value_or(QString());
    item.hasPreview = resource.toBool(p::hasPreview).value_or(true);
    item.blurhash = resource.string(p::metadataBlurhash).value_or(QString());
    if (const auto peer = resource.toInt64(p::metadataLivePhoto); peer && *peer > 0)
        item.livePhotoPeer = peer;
    item.isLivePhotoVideo = resource.toBool(p::hidden).value_or(false);
    item.caption = resource.string(p::metadataCaption).value_or(QString());
    item.isArchived = path.startsWith(u"/.archive/");
    item.duration = resource.toDouble(p::metadataDuration);
    return item;
}

QList<Collaborator> collaborators(const dav::XmlNode *node)
{
    QList<Collaborator> result;
    if (!node)
        return result;
    for (const auto &child : node->children) {
        const auto *id = child.child(u"id"_s);
        const auto *type = child.child(u"type"_s);
        if (!id || !type)
            continue;
        bool ok = false;
        const int typeValue = type->value.toInt(&ok);
        if (!ok || (typeValue != 0 && typeValue != 1 && typeValue != 3 && typeValue != 7))
            continue;
        const auto *label = child.child(u"label"_s);
        result.append({id->value, label ? label->value : id->value, Collaborator::Kind(typeValue)});
    }
    return result;
}

std::optional<Album> album(const dav::Resource &resource, AlbumKind kind)
{
    if (!resource.isCollection())
        return std::nullopt;
    const QString name = resource.lastPathComponent();
    if (name.isEmpty())
        return std::nullopt;
    Album album;
    album.kind = kind;
    album.name = name;
    const auto people = collaborators(resource.node(p::collaborators));
    const QString original = resource.string(p::originalName).value_or(name);
    if (kind == AlbumKind::Shared && !people.isEmpty()) {
        album.ownerId = people.first().id;
        album.ownerDisplayName = people.first().label;
    }
    album.title = kind == AlbumKind::Shared ? Album::titleWithoutOwnerSuffix(original, album.ownerId) : original;
    if (const auto json = resource.jsonText(p::dateRange)) {
        const auto range = QJsonDocument::fromJson(json->toUtf8()).object();
        if (range.value(u"start").isDouble())
            album.dateStart = range.value(u"start").toDouble();
        if (range.value(u"end").isDouble())
            album.dateEnd = range.value(u"end").toDouble();
    }
    if (const auto json = resource.jsonText(p::filters))
        album.filters.json = QJsonDocument::fromJson(json->toUtf8()).object();
    if (const auto modified = resource.httpDate(p::lastModified); modified && *modified > 0)
        album.lastModified = modified;
    album.location = resource.string(p::location).value_or(QString());
    album.description = resource.string(p::albumDescription).value_or(QString());
    if (const auto cover = resource.toInt64(p::cover); cover && *cover > 0)
        album.coverFileId = cover;
    if (const auto last = resource.toInt64(p::lastPhoto); last && *last > 0)
        album.lastPhotoFileId = last;
    album.itemCount = resource.toInt(p::nbItems).value_or(0);
    album.collaborators = kind == AlbumKind::Shared ? QList<Collaborator>() : people;
    album.serverAlbumId = resource.toInt(p::albumId);
    return album;
}

std::optional<Place> place(const dav::Resource &resource)
{
    if (!resource.isCollection())
        return std::nullopt;
    const QString name = resource.lastPathComponent();
    if (name.isEmpty())
        return std::nullopt;
    Place place;
    place.name = name;
    place.countryCode = resource.string(p::placeCountry).value_or(QString());
    place.itemCount = resource.toInt(p::nbItems).value_or(0);
    if (const auto last = resource.toInt64(p::lastPhoto); last && *last > 0)
        place.coverFileId = last;
    return place;
}

static std::optional<QString> davPath(const QString &href)
{
    const auto index = href.indexOf(u"/remote.php/dav/");
    if (index < 0)
        return std::nullopt;
    const QString path = href.mid(index + 16);
    return path.isEmpty() ? std::nullopt : std::optional(path);
}

std::optional<CollectionChild> collectionChild(const dav::Resource &resource)
{
    if (resource.isCollection())
        return std::nullopt;
    const auto fileId = resource.toInt64(p::fileId);
    if (!fileId)
        return std::nullopt;
    const QString childName = resource.lastPathComponent();
    const auto ownerPath = resource.string(p::collectionFileOriginalFilename);
    // Someone else's file has no path in the user's files: it is fetched through the collection, never by its name in
    // the user's root folder, where a different file of that name may be (SPEC §8).
    const auto childPath = ownerPath ? std::nullopt : davPath(resource.href);
    const auto path = ownerPath ? ownerPath : childPath;
    if (!path)
        return std::nullopt;
    auto item = mediaItem(resource, *fileId, *path);
    if (!item)
        return std::nullopt;
    if (childPath) {
        const QString prefix = QString::number(*fileId) + u'-';
        const QString shortName = childName.startsWith(prefix) ? childName.mid(prefix.size()) : childName;
        item->name = resource.string(p::fileName).value_or(shortName);
        item->mountType = MediaItem::collectionChildMountType;
    }
    return CollectionChild{*item, childName, resource.string(p::albumFileOrigin).value_or(QString()),
                           ownerPath.value_or(QString())};
}

} // namespace MediaParser

// MARK: - PhotosApi

PhotosApi::PhotosApi(ServerConnection connection, CancelTokenPtr cancel)
    : m_dav(connection, cancel)
    , m_ocs(connection, cancel)
{
}

dav::Condition PhotosApi::mimeCondition(const QStringList &mimeTypes)
{
    std::vector<dav::Condition> any;
    for (const auto &mime : mimeTypes)
        any.push_back(dav::Condition::eq(p::contentType, mime));
    return dav::Condition::any(std::move(any));
}

static dav::QName orderProperty(PhotosApi::IndexOrder order)
{
    return order == PhotosApi::IndexOrder::CaptureTime ? p::metadataOriginalDateTime : p::lastModified;
}

static QString orderLiteral(PhotosApi::IndexOrder order, double seconds)
{
    return order == PhotosApi::IndexOrder::CaptureTime ? dav::number(seconds) : dav::isoDate(seconds);
}

static std::optional<double> orderValue(PhotosApi::IndexOrder order, const dav::Resource &resource)
{
    return order == PhotosApi::IndexOrder::CaptureTime ? resource.toDouble(p::metadataOriginalDateTime)
                                                        : resource.httpDate(p::lastModified);
}

PhotosApi::IndexPage PhotosApi::indexPage(const QStringList &sourceFolders, const QStringList &mimeTypes,
                                          const QList<dav::QName> &properties, IndexOrder order,
                                          std::optional<double> before, int limit) const
{
    constexpr int boundaryLimit = 50'000;
    const auto prop = orderProperty(order);
    std::vector<dav::Condition> conditions{mimeCondition(mimeTypes)};
    if (before)
        conditions.push_back(dav::Condition::lt(prop, orderLiteral(order, *before)));
    QList<dav::Search::Scope> scopes;
    for (const auto &folder : sourceFolders)
        scopes.append({connection().filesHref(folder)});
    dav::Search search;
    search.select = properties;
    search.scopes = scopes;
    search.condition = dav::Condition::all(std::move(conditions));
    search.orderBy = {{prop, true}};
    search.limit = limit;
    const auto raw = m_dav.search(search, 300'000);
    IndexPage page;
    for (const auto &resource : raw) {
        if (auto item = MediaParser::mediaItem(resource, connection()))
            page.items.push_back(std::move(*item));
    }
    // Whether there is more is decided by what the server sent, not by what could be parsed. Only an empty page ends.
    std::optional<double> last;
    for (auto it = raw.rbegin(); it != raw.rend(); ++it) {
        if (const auto v = orderValue(order, *it)) {
            last = v;
            break;
        }
    }
    if (!last)
        return page;
    const double boundary = std::floor(*last);
    // The cursor has to move back; a server that ignores the condition would otherwise be asked for ever.
    if (before && boundary >= *before)
        return page;
    // Complete the boundary second.
    dav::Search rest;
    rest.select = properties;
    rest.scopes = scopes;
    rest.condition = dav::Condition::all({mimeCondition(mimeTypes), dav::Condition::gte(prop, orderLiteral(order, boundary)),
                                          dav::Condition::lt(prop, orderLiteral(order, boundary + 1))});
    rest.limit = boundaryLimit;
    QSet<FileId> known;
    for (const auto &item : page.items)
        known.insert(item.fileId);
    for (const auto &resource : m_dav.search(rest, 300'000)) {
        if (auto item = MediaParser::mediaItem(resource, connection()); item && !known.contains(item->fileId))
            page.items.push_back(std::move(*item));
    }
    page.next = boundary;
    return page;
}

std::vector<MediaItem> PhotosApi::changedItems(double since, const QStringList &sourceFolders,
                                               const QStringList &mimeTypes, const QList<dav::QName> &properties,
                                               std::optional<int> limit) const
{
    dav::Search search;
    search.select = properties;
    for (const auto &folder : sourceFolders)
        search.scopes.append({connection().filesHref(folder)});
    search.condition = dav::Condition::all(
        {mimeCondition(mimeTypes), dav::Condition::any({dav::Condition::gt(p::lastModified, dav::isoDate(since)),
                                                        dav::Condition::gt(p::uploadTime, dav::number(std::floor(since)))})});
    search.orderBy = {{p::lastModified, true}};
    search.limit = limit;
    std::vector<MediaItem> result;
    for (const auto &resource : m_dav.search(search, 300'000)) {
        if (auto item = MediaParser::mediaItem(resource, connection()))
            result.push_back(std::move(*item));
    }
    return result;
}

std::vector<MediaItem> PhotosApi::items(const QList<FileId> &fileIds, const QList<dav::QName> &properties) const
{
    std::vector<MediaItem> result;
    for (qsizetype start = 0; start < fileIds.size(); start += 50) {
        std::vector<dav::Condition> any;
        for (qsizetype i = start; i < std::min(start + 50, fileIds.size()); ++i)
            any.push_back(dav::Condition::eq(p::fileId, QString::number(fileIds[i])));
        dav::Search search;
        search.select = properties;
        search.scopes = {{connection().filesHref(u"/"_s)}};
        search.condition = dav::Condition::any(std::move(any));
        for (const auto &resource : m_dav.search(search)) {
            if (auto item = MediaParser::mediaItem(resource, connection()))
                result.push_back(std::move(*item));
        }
    }
    return result;
}

QString PhotosApi::folderETag(const QString &path) const
{
    const auto resources = m_dav.propfind(connection().filesUrl(path), 0, {p::etag});
    if (resources.empty())
        return {};
    QString etag = resources.front().string(p::etag).value_or(QString());
    etag.remove(u'"');
    return etag;
}

QStringList PhotosApi::nomediaFolders() const
{
    dav::Search search;
    search.select = {p::fileId, p::size};
    search.scopes = {{connection().filesHref(u"/"_s)}};
    search.condition = dav::Condition::all({dav::Condition::any({dav::Condition::eq(p::displayName, u".nomedia"_s),
                                                                 dav::Condition::eq(p::displayName, u".noimage"_s)}),
                                            dav::Condition::eq(p::size, u"0"_s)});
    QStringList folders;
    for (const auto &resource : m_dav.search(search)) {
        const auto path = connection().userPath(resource.href);
        if (!path)
            continue;
        const auto name = path->section(u'/', -1);
        if (name != u".nomedia" && name != u".noimage")
            continue;
        QString folder = path->section(u'/', 0, -2);
        folders.append(folder.isEmpty() ? u"/"_s : folder);
    }
    return folders;
}

std::optional<QString> PhotosApi::currentPath(FileId fileId) const
{
    dav::Search search;
    search.select = {p::fileId};
    search.scopes = {{connection().filesHref(u"/"_s)}};
    search.condition = dav::Condition::eq(p::fileId, QString::number(fileId));
    for (const auto &resource : m_dav.search(search)) {
        if (resource.toInt64(p::fileId) == fileId)
            return connection().userPath(resource.href);
    }
    return std::nullopt;
}

QSet<FileId> PhotosApi::favoriteIds(const QStringList &folders, const QStringList &mimeTypes, int limit,
                                    int *answered) const
{
    dav::Search search;
    search.select = {p::fileId};
    for (const auto &folder : folders)
        search.scopes.append({connection().filesHref(folder)});
    search.condition = dav::Condition::all({mimeCondition(mimeTypes), dav::Condition::eq(p::favorite, u"1"_s)});
    search.limit = limit;
    const auto resources = m_dav.search(search, 300'000);
    if (answered)
        *answered = int(resources.size());
    QSet<FileId> ids;
    for (const auto &resource : resources) {
        if (const auto id = resource.toInt64(p::fileId))
            ids.insert(*id);
    }
    return ids;
}

QUrl PhotosApi::albumsHomeUrl(AlbumKind kind) const
{
    const auto uid = connection().userId;
    return connection().davUrl(u"photos/"_s + uid + (kind == AlbumKind::Shared ? u"/sharedalbums/"_s : u"/albums/"_s));
}

QUrl PhotosApi::albumUrl(const Album &album) const
{
    const auto uid = connection().userId;
    switch (album.kind) {
    case AlbumKind::Own:
        return connection().davUrl(u"photos/"_s + uid + u"/albums/"_s + album.name + u'/');
    case AlbumKind::Shared:
        return connection().davUrl(u"photos/"_s + uid + u"/sharedalbums/"_s + album.name + u'/');
    case AlbumKind::PublicLink:
        return connection().davUrl(u"photospublic/"_s + (album.publicToken.isEmpty() ? album.name : album.publicToken) +
                                   u'/');
    }
    return {};
}

std::vector<Album> PhotosApi::listAlbums(AlbumKind kind, bool extended) const
{
    auto properties = p::album();
    if (extended)
        properties += p::albumExtended();
    const auto resources = m_dav.propfind(albumsHomeUrl(kind), 1, properties);
    std::vector<Album> albums;
    for (size_t i = 1; i < resources.size(); ++i) {
        if (auto album = MediaParser::album(resources[i], kind))
            albums.push_back(std::move(*album));
    }
    return albums;
}

std::vector<MediaParser::CollectionChild> PhotosApi::albumContent(const Album &album) const
{
    std::vector<MediaParser::CollectionChild> children;
    for (const auto &resource : m_dav.propfind(albumUrl(album), 1, p::collectionChild(), 300'000)) {
        if (auto child = MediaParser::collectionChild(resource))
            children.push_back(std::move(*child));
    }
    return children;
}

void PhotosApi::createAlbum(const QString &name, const QString &location) const
{
    const auto url = connection().davUrl(u"photos/"_s + connection().userId + u"/albums/"_s + name + u'/');
    m_dav.mkcol(url);
    if (!location.isEmpty())
        m_dav.proppatch(url, {{p::location, {location}}});
}

void PhotosApi::renameAlbum(const Album &album, const QString &newName) const
{
    m_dav.move(albumUrl(album), connection().davUrl(u"photos/"_s + connection().userId + u"/albums/"_s + newName + u'/'));
}

void PhotosApi::deleteAlbum(const Album &album) const
{
    m_dav.remove(albumUrl(album));
}

void PhotosApi::updateAlbum(const Album &album, std::optional<QString> location, std::optional<QString> description,
                            std::optional<FileId> cover) const
{
    QList<std::pair<dav::QName, dav::PropValue>> set;
    if (location)
        set.append({p::location, {*location}});
    if (description)
        set.append({p::albumDescription, {*description}});
    if (cover)
        set.append({p::cover, {QString::number(*cover)}});
    if (!set.isEmpty())
        m_dav.proppatch(albumUrl(album), set);
}

void PhotosApi::setCollaborators(const Album &album, const QList<Collaborator> &collaborators) const
{
    QJsonArray entries;
    for (const auto &c : collaborators) {
        const QString id = c.type == Collaborator::Kind::PublicLink && c.id.size() != 32 ? QString() : c.id;
        entries.append(QJsonObject{{u"id"_s, id}, {u"label"_s, c.label}, {u"type"_s, int(c.type)}});
    }
    m_dav.proppatch(albumUrl(album),
                    {{p::collaborators, {QString::fromUtf8(QJsonDocument(entries).toJson(QJsonDocument::Compact))}}});
}

void PhotosApi::addToAlbum(const Album &album, const QString &userPath) const
{
    const QString name = userPath.section(u'/', -1);
    QUrl destination = albumUrl(album);
    destination = QUrl::fromEncoded(destination.toEncoded() + ServerConnection::encodeSegment(name).toLatin1());
    try {
        m_dav.copy(connection().filesUrl(userPath), destination);
    } catch (const NetworkError &error) {
        if (error.kind() != NetworkError::Kind::Conflict)
            throw; // 409: already in the album
    }
}

void PhotosApi::removeFromAlbum(const Album &album, const QString &childName) const
{
    QUrl url = albumUrl(album);
    url = QUrl::fromEncoded(url.toEncoded() + ServerConnection::encodeSegment(childName).toLatin1());
    m_dav.remove(url);
}

std::vector<Place> PhotosApi::listPlaces(bool withCountry) const
{
    QList<dav::QName> properties{p::lastPhoto, p::nbItems};
    if (withCountry)
        properties.append(p::placeCountry);
    const auto resources =
        m_dav.propfind(connection().davUrl(u"photos/"_s + connection().userId + u"/places/"_s), 1, properties);
    std::vector<Place> places;
    for (size_t i = 1; i < resources.size(); ++i) {
        if (auto place = MediaParser::place(resources[i]))
            places.push_back(std::move(*place));
    }
    return places;
}

std::vector<MediaParser::CollectionChild> PhotosApi::placeContent(const QString &place) const
{
    std::vector<MediaParser::CollectionChild> children;
    const auto url = connection().davUrl(u"photos/"_s + connection().userId + u"/places/"_s + place + u'/');
    for (const auto &resource : m_dav.propfind(url, 1, p::collectionChild(), 300'000)) {
        if (auto child = MediaParser::collectionChild(resource))
            children.push_back(std::move(*child));
    }
    return children;
}

void PhotosApi::setFavorite(const QString &userPath, bool favorite) const
{
    m_dav.proppatch(connection().filesUrl(userPath), {{p::favorite, {favorite ? u"1"_s : u"0"_s}}});
}

void PhotosApi::remove(const QString &userPath, const QString &ifMatch) const
{
    m_dav.remove(connection().filesUrl(userPath), ifMatch);
}

void PhotosApi::move(const QString &userPath, const QString &destination, const QString &ifMatch) const
{
    try {
        m_dav.move(connection().filesUrl(userPath), connection().filesUrl(destination), false, ifMatch);
    } catch (const NetworkError &error) {
        if (error.kind() != NetworkError::Kind::Conflict)
            throw;
        m_dav.mkcolRecursive(destination.section(u'/', 0, -2));
        m_dav.move(connection().filesUrl(userPath), connection().filesUrl(destination), false, ifMatch);
    }
}

static std::optional<QString> rawConfigValue(const QJsonValue &value)
{
    if (value.isString())
        return value.toString();
    if (value.isBool())
        return value.toBool() ? u"true"_s : u"false"_s;
    if (value.isArray())
        return QString::fromUtf8(QJsonDocument(value.toArray()).toJson(QJsonDocument::Compact));
    if (value.isObject())
        return QString::fromUtf8(QJsonDocument(value.toObject()).toJson(QJsonDocument::Compact));
    if (value.isDouble())
        return dav::number(value.toDouble());
    return std::nullopt;
}

PhotosUserConfig PhotosApi::userConfig() const
{
    PhotosUserConfig config;
    try {
        const auto values = m_ocs.request("GET", u"ocs/v2.php/apps/photos/api/v1/config"_s).toObject();
        for (auto it = values.begin(); it != values.end(); ++it) {
            if (const auto raw = rawConfigValue(it.value()))
                config.apply(it.key(), *raw);
        }
    } catch (const NetworkError &error) {
        if (error.kind() != NetworkError::Kind::NotFound && error.kind() != NetworkError::Kind::Conflict &&
            !(error.kind() == NetworkError::Kind::Ocs && (error.status() == 404 || error.status() == 998)))
            throw;
        const auto state = InitialStateScraper::fetch(connection(), m_dav.cancelToken());
        if (state.isEmpty())
            throw NetworkError(NetworkError::Kind::InvalidResponse, u"Photos settings"_s);
        for (const auto &key : PhotosUserConfig::keys()) {
            if (state.contains(key)) {
                if (const auto raw = rawConfigValue(state.value(key)))
                    config.apply(key, *raw);
            }
        }
    }
    return config;
}

void PhotosApi::setUserConfig(const QString &key, const QString &value) const
{
    Request request;
    request.method = "PUT";
    request.url = connection().url(u"index.php/apps/photos/api/v1/config/"_s + key);
    request.headers = connection().standardHeaders();
    request.header("Content-Type", "application/json").header("Accept", "application/json");
    request.body = QJsonDocument(QJsonObject{{u"value"_s, value}}).toJson(QJsonDocument::Compact);
    HttpClient::throwIfError(m_dav.send(request));
}

QUrl PhotosApi::previewUrl(FileId fileId, int size, const QString &etag) const
{
    QUrlQuery query;
    query.addQueryItem(u"x"_s, QString::number(size));
    query.addQueryItem(u"y"_s, QString::number(size));
    if (!etag.isEmpty())
        query.addQueryItem(u"etag"_s, etag);
    return connection().url(u"index.php/apps/photos/api/v1/preview/"_s + QString::number(fileId), query);
}

QUrl PhotosApi::publicPreviewUrl(FileId fileId, int size, const QString &token) const
{
    QUrlQuery query;
    query.addQueryItem(u"x"_s, QString::number(size));
    query.addQueryItem(u"y"_s, QString::number(size));
    query.addQueryItem(u"token"_s, token);
    return connection().url(u"index.php/apps/photos/api/v1/publicPreview/"_s + QString::number(fileId), query);
}

QUrl PhotosApi::directDownloadUrl(FileId fileId) const
{
    const auto data = m_ocs.request("POST", u"ocs/v2.php/apps/dav/api/v1/direct"_s, {},
                                    {{u"fileId"_s, QString::number(fileId)}});
    const QUrl url(data.toObject().value(u"url").toString());
    if (!url.isValid())
        throw NetworkError(NetworkError::Kind::InvalidResponse, u"direct download"_s);
    return url;
}

// MARK: - Initial state

namespace InitialStateScraper {

QHash<QString, QJsonValue> parse(const QString &html)
{
    QHash<QString, QJsonValue> result;
    const QString marker = u"initial-state-photos-"_s;
    qsizetype from = 0;
    while (true) {
        const auto idStart = html.indexOf(marker, from);
        if (idStart < 0)
            break;
        const auto keyStart = idStart + marker.size();
        from = keyStart;
        qsizetype keyEnd = keyStart;
        while (keyEnd < html.size() && html[keyEnd] != u'"' && html[keyEnd] != u'\'')
            ++keyEnd;
        if (keyEnd >= html.size())
            break;
        const QString key = html.mid(keyStart, keyEnd - keyStart);
        const auto tagStart = html.lastIndexOf(u'<', idStart);
        const auto tagEnd = html.indexOf(u'>', keyStart);
        if (tagStart < 0 || tagEnd < 0)
            continue;
        const QString tag = html.mid(tagStart, tagEnd - tagStart);
        auto valueAt = tag.indexOf(u"value=\"");
        QChar quote = u'"';
        if (valueAt < 0) {
            valueAt = tag.indexOf(u"value='");
            quote = u'\'';
        }
        if (valueAt < 0)
            continue;
        const auto valueStart = valueAt + 7;
        const auto valueEnd = tag.indexOf(quote, valueStart);
        if (valueEnd < 0)
            continue;
        const auto decoded = QByteArray::fromBase64(tag.mid(valueStart, valueEnd - valueStart).toLatin1());
        // The value is any JSON value; wrap it to parse scalars too.
        const auto doc = QJsonDocument::fromJson("[" + decoded + "]");
        if (!doc.isArray() || doc.array().isEmpty())
            continue;
        result.insert(key, doc.array().first());
    }
    return result;
}

QHash<QString, QJsonValue> fetch(const ServerConnection &connection, const CancelTokenPtr &cancel)
{
    Request request;
    request.url = connection.url(u"index.php/apps/photos/"_s);
    request.header("Authorization", connection.authorizationHeader())
        .header("User-Agent", userAgent().toUtf8())
        .header("Accept", "text/html");
    request.timeoutMs = 30'000;
    const auto response = HttpClient::forCurrentThread().send(request, cancel);
    HttpClient::throwIfError(response);
    return parse(response.text());
}

} // namespace InitialStateScraper

} // namespace ncp::net
