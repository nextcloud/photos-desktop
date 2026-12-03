// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "LabelsApi.h"

#include "PhotosApi.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace ncp::net {

namespace p = dav::prop;

namespace {

// Functions, not globals: the namespace strings are globals of another translation unit (no initialisation order).
dav::QName tagIdProp()
{
    return p::oc(u"id");
}
dav::QName filesAssignedProp()
{
    return p::nc(u"files-assigned");
}
dav::QName referenceFileIdProp()
{
    return p::nc(u"reference-fileid");
}
dav::QName tagColorProp()
{
    return p::nc(u"color");
}
dav::QName facePreviewImageProp()
{
    return p::nc(u"face-preview-image");
}

QList<dav::QName> tagProperties()
{
    return {tagIdProp(),         p::tagDisplayName,     p::tagUserVisible, p::tagUserAssignable, p::tagCanAssign,
            filesAssignedProp(), referenceFileIdProp(), tagColorProp()};
}

std::optional<QRectF> boxFrom(const QJsonObject &object)
{
    if (!object.contains(u"x"_s) || !object.contains(u"width"_s))
        return std::nullopt;
    return QRectF(object[u"x"].toDouble(), object[u"y"].toDouble(), object[u"width"].toDouble(), object[u"height"].toDouble());
}

qint64 jsonId(const QJsonValue &value)
{
    return value.isString() ? value.toString().toLongLong() : value.toInteger();
}

} // namespace

// MARK: - Parsers

namespace LabelsParser {

std::optional<PersonInfo> person(const dav::Resource &resource)
{
    if (!resource.isCollection())
        return std::nullopt;
    PersonInfo person;
    person.name = resource.lastPathComponent();
    if (person.name.isEmpty())
        return std::nullopt;
    person.itemCount = resource.toInt(p::nbItems).value_or(0);
    if (const auto json = resource.jsonText(facePreviewImageProp())) {
        const auto object = QJsonDocument::fromJson(json->toUtf8()).object();
        if (const qint64 id = jsonId(object[u"fileid"]); id > 0)
            person.coverFileId = id;
        person.coverBox = boxFrom(object[u"detection"].toObject());
    }
    return person;
}

std::optional<PersonPhoto> personPhoto(const dav::Resource &resource, const ServerConnection &connection)
{
    if (resource.isCollection())
        return std::nullopt;
    const auto fileId = resource.toInt64(p::fileId);
    if (!fileId)
        return std::nullopt;
    PersonPhoto photo;
    photo.childName = resource.lastPathComponent();
    qsizetype digits = 0;
    while (digits < photo.childName.size() && photo.childName[digits].isDigit())
        ++digits;
    if (digits == 0)
        return std::nullopt;
    photo.detectionId = photo.childName.left(digits).toLongLong();
    // realpath is "/<uid>/files/<path>".
    QString path = resource.string(p::realPath).value_or(QString());
    const QString prefix = u'/' + connection.userId + u"/files"_s;
    if (path.startsWith(prefix + u'/'))
        path = path.mid(prefix.size());
    if (path.isEmpty())
        path = u'/' + photo.childName.mid(digits + 1);
    auto item = MediaParser::mediaItem(resource, *fileId, path);
    if (!item)
        return std::nullopt;
    photo.item = std::move(*item);
    // testdata: every detection on the file is listed; this child is the one with its id.
    const auto detections =
        QJsonDocument::fromJson(resource.jsonText(p::faceDetections).value_or(QString()).toUtf8()).array();
    for (const auto &detection : detections) {
        const auto object = detection.toObject();
        if (jsonId(object[u"id"]) == photo.detectionId) {
            photo.box = boxFrom(object);
            break;
        }
    }
    return photo;
}

std::optional<TagInfo> tag(const dav::Resource &resource)
{
    const auto id = resource.toInt64(tagIdProp());
    const auto name = resource.string(p::tagDisplayName);
    if (!id || !name)
        return std::nullopt;
    TagInfo tag;
    tag.id = *id;
    tag.name = *name;
    tag.isUserVisible = resource.toBool(p::tagUserVisible).value_or(true);
    tag.isUserAssignable = resource.toBool(p::tagUserAssignable).value_or(true);
    tag.canAssign = resource.toBool(p::tagCanAssign).value_or(true);
    tag.itemCount = resource.toInt(filesAssignedProp()).value_or(0);
    if (const auto cover = resource.toInt64(referenceFileIdProp()); cover && *cover > 0)
        tag.coverFileId = cover;
    tag.color = resource.string(tagColorProp()).value_or(QString());
    return tag;
}

std::optional<qint64> createdTagId(const QByteArray &contentLocation)
{
    QByteArray trimmed = contentLocation.trimmed();
    while (trimmed.endsWith('/'))
        trimmed.chop(1);
    bool ok = false;
    const qint64 id = trimmed.mid(trimmed.lastIndexOf('/') + 1).toLongLong(&ok);
    return ok && id > 0 ? std::optional(id) : std::nullopt;
}

std::vector<FolderEntry> subfolders(const std::vector<dav::Resource> &resources, const ServerConnection &connection,
                                    const QString &folder, const QStringList &nomediaPaths)
{
    QString own = folder.startsWith(u'/') ? folder : u'/' + folder;
    while (own.size() > 1 && own.endsWith(u'/'))
        own.chop(1);
    std::vector<FolderEntry> result;
    for (const auto &resource : resources) {
        if (!resource.isCollection())
            continue;
        const auto path = connection.userPath(resource.href);
        if (!path || *path == own)
            continue;
        const QString name = path->section(u'/', -1);
        if (name.isEmpty() || name.startsWith(u'.'))
            continue;
        const bool excluded = std::any_of(nomediaPaths.begin(), nomediaPaths.end(), [&](QString marker) {
            if (!marker.startsWith(u'/'))
                marker.prepend(u'/');
            while (marker.size() > 1 && marker.endsWith(u'/'))
                marker.chop(1);
            return *path == marker || path->startsWith(marker + u'/');
        });
        if (excluded)
            continue;
        QString etag = resource.string(p::etag).value_or(QString());
        etag.remove(u'"');
        result.push_back({*path, name, resource.toInt64(p::fileId).value_or(0), etag});
    }
    std::sort(result.begin(), result.end(), [](const FolderEntry &a, const FolderEntry &b) {
        return QString::localeAwareCompare(a.name, b.name) < 0;
    });
    return result;
}

} // namespace LabelsParser

// MARK: - API

LabelsApi::LabelsApi(ServerConnection connection, CancelTokenPtr cancel)
    : m_dav(connection, cancel)
    , m_ocs(connection, cancel)
    , m_cancel(std::move(cancel))
{
}

Request LabelsApi::recognizeRequest(const QByteArray &method, const QUrl &url, const QString &key) const
{
    Request request;
    request.method = method;
    request.url = url;
    request.headers = m_dav.connection().standardHeaders();
    if (!key.isEmpty())
        request.header("X-Recognize-Api-Key", key.toUtf8());
    return request;
}

std::vector<dav::Resource> LabelsApi::recognizePropfind(const QString &path, const QList<dav::QName> &properties,
                                                        const QString &key) const
{
    auto request = recognizeRequest("PROPFIND", m_dav.connection().davUrl(path), key);
    request.header("Depth", "1");
    request.header("Content-Type", "application/xml; charset=utf-8");
    request.body = dav::propfindBody(properties);
    request.retry = true;
    const auto response = m_dav.send(request);
    HttpClient::throwIfError(response);
    auto resources = dav::parseMultiStatus(response.data);
    if (!resources)
        throw NetworkError(NetworkError::Kind::InvalidResponse, u"PROPFIND"_s);
    return std::move(*resources);
}

std::vector<PersonInfo> LabelsApi::people(const QString &key) const
{
    const auto &c = m_dav.connection();
    const auto resources =
        recognizePropfind(u"recognize/"_s + c.userId + u"/faces/"_s, {p::resourceType, p::nbItems, facePreviewImageProp()}, key);
    std::vector<PersonInfo> result;
    for (size_t i = 1; i < resources.size(); ++i) { // the first is the collection itself
        if (auto person = LabelsParser::person(resources[i]))
            result.push_back(std::move(*person));
    }
    std::stable_sort(result.begin(), result.end(), [](const PersonInfo &a, const PersonInfo &b) { return a.itemCount > b.itemCount; });
    return result;
}

std::vector<PersonPhoto> LabelsApi::personPhotos(const QString &name, const QString &key) const
{
    const auto &c = m_dav.connection();
    auto properties = p::mediaIndex();
    properties << p::realPath << p::fileName << p::resourceType << p::faceDetections; // testdata: face boxes
    const auto resources = recognizePropfind(u"recognize/"_s + c.userId + u"/faces/"_s + name + u'/', properties, key);
    std::vector<PersonPhoto> result;
    for (const auto &resource : resources) {
        if (auto photo = LabelsParser::personPhoto(resource, c))
            result.push_back(std::move(*photo));
    }
    return result;
}

void LabelsApi::renamePerson(const QString &name, const QString &newName, const QString &key) const
{
    const auto &c = m_dav.connection();
    const QString base = u"recognize/"_s + c.userId + u"/faces/"_s;
    auto request = recognizeRequest("MOVE", c.davUrl(base + name + u'/'), key);
    request.header("Destination", c.davUrl(base + newName + u'/').toEncoded());
    request.header("Overwrite", "F");
    HttpClient::throwIfError(m_dav.send(request));
}

QString LabelsApi::fetchRecognizeKey(bool companionApi) const
{
    if (companionApi) {
        try {
            const auto data = m_ocs.request("GET", u"ocs/v2.php/apps/photos/api/v1/recognize/key"_s);
            const QString key = data.toObject().value(u"key").toString();
            if (!key.isEmpty())
                return key;
        } catch (const NetworkError &error) {
            if (error.kind() == NetworkError::Kind::Cancelled || error.kind() == NetworkError::Kind::Unauthorized)
                throw;
        }
    }
    const auto state = InitialStateScraper::fetch(m_dav.connection(), m_cancel);
    return state.value(u"recognizeApiKey"_s).toString();
}

std::vector<TagInfo> LabelsApi::tagsInUse() const
{
    const auto resources = m_dav.propfind(m_dav.connection().davUrl(u"systemtags-assigned/image/"_s), 1, tagProperties());
    std::vector<TagInfo> result;
    for (const auto &resource : resources) {
        if (auto tag = LabelsParser::tag(resource))
            result.push_back(std::move(*tag));
    }
    std::stable_sort(result.begin(), result.end(), [](const TagInfo &a, const TagInfo &b) { return a.itemCount > b.itemCount; });
    return result;
}

std::vector<TagInfo> LabelsApi::assignableTags() const
{
    const auto resources = m_dav.propfind(m_dav.connection().davUrl(u"systemtags/"_s), 1, tagProperties());
    std::vector<TagInfo> result;
    for (const auto &resource : resources) {
        auto tag = LabelsParser::tag(resource);
        if (tag && tag->isUserVisible && tag->isUserAssignable)
            result.push_back(std::move(*tag));
    }
    return result;
}

std::vector<MediaItem> LabelsApi::tagContent(qint64 id) const
{
    const auto &c = m_dav.connection();
    const auto resources = m_dav.report(c.filesUrl(u"/"_s), dav::filterFilesBody(p::mediaIndex(), {id}, false));
    std::vector<MediaItem> result;
    for (const auto &resource : resources) {
        if (auto item = MediaParser::mediaItem(resource, c))
            result.push_back(std::move(*item));
    }
    return result;
}

QSet<FileId> LabelsApi::tagMemberIds(qint64 id) const
{
    const auto resources = m_dav.report(m_dav.connection().filesUrl(u"/"_s), dav::filterFilesBody({p::fileId}, {id}, false));
    QSet<FileId> result;
    for (const auto &resource : resources) {
        if (const auto fileId = resource.toInt64(p::fileId))
            result.insert(*fileId);
    }
    return result;
}

void LabelsApi::assignTag(const TagInfo &tag, FileId fileId) const
{
    const auto &c = m_dav.connection();
    Request request;
    request.method = "PUT";
    request.url = c.davUrl(u"systemtags-relations/files/%1/%2"_s.arg(fileId).arg(tag.id));
    request.headers = c.standardHeaders();
    request.header("Content-Type", "application/json");
    request.body = QJsonDocument(QJsonObject{{u"id"_s, tag.id},
                                             {u"name"_s, tag.name},
                                             {u"userVisible"_s, tag.isUserVisible},
                                             {u"userAssignable"_s, tag.isUserAssignable},
                                             {u"canAssign"_s, tag.canAssign}})
                       .toJson(QJsonDocument::Compact);
    try {
        HttpClient::throwIfError(m_dav.send(request));
    } catch (const NetworkError &error) {
        if (error.kind() != NetworkError::Kind::Conflict)
            throw;
    }
}

void LabelsApi::unassignTag(qint64 id, FileId fileId) const
{
    try {
        m_dav.remove(m_dav.connection().davUrl(u"systemtags-relations/files/%1/%2"_s.arg(fileId).arg(id)));
    } catch (const NetworkError &error) {
        if (error.kind() != NetworkError::Kind::NotFound)
            throw;
    }
}

TagInfo LabelsApi::createTag(const QString &name) const
{
    const auto &c = m_dav.connection();
    Request request;
    request.method = "POST";
    request.url = c.davUrl(u"systemtags/"_s);
    request.headers = c.standardHeaders();
    request.header("Content-Type", "application/json");
    request.body = QJsonDocument(QJsonObject{{u"name"_s, name},
                                             {u"userVisible"_s, true},
                                             {u"userAssignable"_s, true},
                                             {u"canAssign"_s, true}})
                       .toJson(QJsonDocument::Compact);
    const auto response = m_dav.send(request);
    if (response.status == 409) {
        for (const auto &existing : assignableTags()) {
            if (existing.name.compare(name, Qt::CaseInsensitive) == 0)
                return existing;
        }
    }
    HttpClient::throwIfError(response);
    const auto id = LabelsParser::createdTagId(response.header("content-location"));
    if (!id)
        throw NetworkError(NetworkError::Kind::InvalidResponse, u"tag without id"_s);
    TagInfo tag;
    tag.id = *id;
    tag.name = name;
    return tag;
}

std::vector<FolderEntry> LabelsApi::subfolders(const QString &folder, const QStringList &nomediaPaths) const
{
    const auto &c = m_dav.connection();
    QString path = folder.endsWith(u'/') ? folder : folder + u'/';
    const auto resources = m_dav.propfind(c.filesUrl(path), 1, {p::resourceType, p::fileId, p::etag}, 120'000);
    return LabelsParser::subfolders(resources, c, folder, nomediaPaths);
}

} // namespace ncp::net
