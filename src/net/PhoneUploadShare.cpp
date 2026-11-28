// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "PhoneUploadShare.h"

#include <QJsonArray>
#include <QJsonObject>

using namespace Qt::StringLiterals;

namespace ncp::net::PhoneUploadShare {

static const QString sharesPath = u"ocs/v2.php/apps/files_sharing/api/v1/shares"_s;

static QString text(const QJsonValue &value)
{
    if (value.isString())
        return value.toString();
    if (value.isDouble())
        return QString::number(qint64(value.toDouble()));
    return {};
}

PhoneUploadLink parse(const QJsonValue &data)
{
    // A create answers with the share; some servers wrap it in a one-element list.
    const QJsonObject object = data.isArray() ? data.toArray().first().toObject() : data.toObject();
    PhoneUploadLink link;
    link.id = text(object.value(u"id"));
    link.token = object.value(u"token").toString();
    link.url = object.value(u"url").toString();
    link.path = object.value(u"path").toString();
    link.expiration = object.value(u"expiration").toString();
    link.permissions = object.value(u"permissions").toInt();
    const QJsonValue hide = object.value(u"hide_download");
    link.hideDownload = hide.isBool() ? hide.toBool() : hide.toInt() != 0;
    return link;
}

PhoneUploadLink create(const OcsClient &ocs, const QString &folder, const QDate &expires, const QString &password)
{
    QList<std::pair<QString, QString>> form{
        {u"path"_s, folder},
        {u"shareType"_s, u"3"_s},
        {u"permissions"_s, QString::number(createOnly)},
        {u"publicUpload"_s, u"true"_s},
        {u"hideDownload"_s, u"true"_s},
        {u"expireDate"_s, expires.toString(Qt::ISODate)},
    };
    if (!password.isEmpty())
        form.append({u"password"_s, password});
    const QUrlQuery query{{u"format"_s, u"json"_s}};
    return parse(ocs.request("POST", sharesPath, query, form));
}

void configure(const OcsClient &ocs, const QString &shareId, const QString &label)
{
    const QUrlQuery query{{u"format"_s, u"json"_s}};
    ocs.request("PUT", sharesPath + u'/' + shareId, query, {{u"hideDownload"_s, u"true"_s}, {u"label"_s, label}});
}

void remove(const OcsClient &ocs, const QString &shareId)
{
    const QUrlQuery query{{u"format"_s, u"json"_s}};
    ocs.request("DELETE", sharesPath + u'/' + shareId, query);
}

std::vector<PhoneUploadArrival> parseListing(const std::vector<dav::Resource> &resources, const ServerConnection &connection,
                                             const QString &folder)
{
    std::vector<PhoneUploadArrival> result;
    QString normalizedFolder = folder;
    while (normalizedFolder.endsWith(u'/'))
        normalizedFolder.chop(1);
    for (const auto &resource : resources) {
        if (resource.isCollection())
            continue;
        const auto path = connection.userPath(resource.href);
        if (!path)
            continue;
        QString own = *path;
        while (own.endsWith(u'/'))
            own.chop(1);
        if (own == normalizedFolder)
            continue;
        PhoneUploadArrival arrival;
        arrival.fileId = resource.toInt64(dav::prop::fileId).value_or(0);
        arrival.path = own;
        arrival.name = resource.lastPathComponent();
        arrival.mimeType = resource.string(dav::prop::contentType).value_or(QString());
        arrival.size = resource.toInt64(dav::prop::contentLength).value_or(0);
        if (arrival.fileId > 0)
            result.push_back(arrival);
    }
    return result;
}

std::vector<PhoneUploadArrival> list(const DavClient &dav, const QString &folder)
{
    const auto resources = dav.propfind(dav.connection().filesUrl(folder), 1,
                                        {dav::prop::fileId, dav::prop::contentType, dav::prop::contentLength,
                                         dav::prop::resourceType, dav::prop::displayName},
                                        30'000);
    return parseListing(resources, dav.connection(), folder);
}

QString folderFor(const QString &base, const QDate &date)
{
    QString root = base.isEmpty() ? u"/Photos"_s : base;
    while (root.size() > 1 && root.endsWith(u'/'))
        root.chop(1);
    if (!root.startsWith(u'/'))
        root.prepend(u'/');
    return (root == u"/" ? QString() : root) + u"/From phone/"_s + date.toString(Qt::ISODate);
}

} // namespace ncp::net::PhoneUploadShare
