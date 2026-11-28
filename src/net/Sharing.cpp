// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Sharing.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QSet>

using namespace Qt::StringLiterals;

namespace ncp::net {

namespace p = dav::prop;

namespace ShareeSearch {

std::vector<Sharee> search(const OcsClient &ocs, const QString &term, int limit)
{
    QUrlQuery query;
    // "+" would reach PHP as a space.
    query.addQueryItem(u"search"_s, QString(term).replace(u'+', u"%2B"_s));
    query.addQueryItem(u"itemType"_s, u"file"_s);
    query.addQueryItem(u"lookup"_s, u"false"_s);
    query.addQueryItem(u"perPage"_s, QString::number(limit));
    query.addQueryItem(u"shareType[]"_s, u"0"_s);
    query.addQueryItem(u"shareType[]"_s, u"1"_s);
    const auto data = ocs.request("GET", u"ocs/v2.php/apps/files_sharing/api/v1/sharees"_s, query);
    return parse(data, ocs.connection().userId);
}

std::vector<Sharee> parse(const QJsonValue &data, const QString &ownUserId)
{
    std::vector<Sharee> result;
    QSet<QString> seen;
    const QJsonObject root = data.toObject();
    for (const QJsonObject &source : {root.value(u"exact").toObject(), root}) {
        for (const auto group : {u"users", u"groups"}) {
            for (const auto &value : source.value(QString::fromUtf16(group)).toArray()) {
                const auto entry = value.toObject();
                const auto inner = entry.value(u"value").toObject();
                const int type = inner.value(u"shareType").toInt(-1);
                const QString shareWith = inner.value(u"shareWith").toVariant().toString();
                if ((type != 0 && type != 1) || shareWith.isEmpty())
                    continue;
                if (type == 0 && shareWith == ownUserId)
                    continue;
                Sharee sharee;
                sharee.id = shareWith;
                sharee.isGroup = type == 1;
                sharee.label = entry.value(u"label").toString(shareWith);
                if (sharee.label.isEmpty())
                    sharee.label = shareWith;
                sharee.detail = entry.value(u"subline").toString();
                if (sharee.detail.isEmpty())
                    sharee.detail = entry.value(u"shareWithDisplayNameUnique").toString();
                if (sharee.detail == sharee.label)
                    sharee.detail.clear();
                const QString key = QString::number(type) + u':' + shareWith;
                if (seen.contains(key))
                    continue;
                seen.insert(key);
                result.push_back(std::move(sharee));
            }
        }
    }
    return result;
}

} // namespace ShareeSearch

// MARK: - Public albums

ServerConnection PublicAlbumApi::connectionFor(const QUrl &serverUrl, const QString &token)
{
    return ServerConnection(serverUrl, token, token, QString());
}

PublicAlbumApi::PublicAlbumApi(const QUrl &serverUrl, QString token, CancelTokenPtr cancel)
    : m_dav(connectionFor(serverUrl, token), std::move(cancel))
    , m_token(std::move(token))
{
}

QUrl PublicAlbumApi::albumUrl() const
{
    return connection().davUrl(u"photospublic/"_s + m_token + u'/');
}

Album PublicAlbumApi::album() const
{
    auto properties = p::album();
    properties << p::cover << p::albumDescription;
    const auto resources = m_dav.propfind(albumUrl(), 0, properties);
    if (resources.empty())
        throw NetworkError(NetworkError::Kind::NotFound, u"public album"_s);
    auto album = MediaParser::album(resources.front(), AlbumKind::PublicLink);
    if (!album)
        throw NetworkError(NetworkError::Kind::InvalidResponse, u"public album"_s);
    album->publicToken = m_token;
    album->collaborators.clear();
    return *album;
}

std::vector<MediaParser::CollectionChild> PublicAlbumApi::content() const
{
    std::vector<MediaParser::CollectionChild> children;
    for (const auto &resource : m_dav.propfind(albumUrl(), 1, p::collectionChild(), 300'000)) {
        if (auto child = MediaParser::collectionChild(resource))
            children.push_back(std::move(*child));
    }
    return children;
}

QUrl PublicAlbumApi::originalUrl(const QString &childName) const
{
    return QUrl::fromEncoded(albumUrl().toEncoded() + ServerConnection::encodeSegment(childName).toLatin1());
}

void PublicAlbumApi::download(const QString &childName, const QString &file) const
{
    m_dav.download(originalUrl(childName), file);
}

} // namespace ncp::net
