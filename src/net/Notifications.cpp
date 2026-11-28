// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosNetworking/Push/NotifyPush.swift (the protocol part).

#include "Notifications.h"

#include <QJsonArray>
#include <QJsonDocument>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace ncp::net::Notifications {

std::vector<ServerNotification> parse(const QByteArray &body)
{
    std::vector<ServerNotification> result;
    const auto root = QJsonDocument::fromJson(body).object();
    const auto data = root.value(u"ocs").toObject().value(u"data").toArray();
    for (const auto &value : data) {
        const auto o = value.toObject();
        ServerNotification n;
        n.id = o.value(u"notification_id").toInteger();
        n.app = o.value(u"app").toString();
        n.objectType = o.value(u"object_type").toString();
        n.objectId = o.value(u"object_id").toVariant().toString();
        n.subject = o.value(u"subject").toString();
        n.message = o.value(u"message").toString();
        n.link = o.value(u"link").toString();
        n.datetime = o.value(u"datetime").toString();
        if (n.id > 0)
            result.push_back(std::move(n));
    }
    return result;
}

std::vector<ServerNotification> newForPhotos(const std::vector<ServerNotification> &all, qint64 lastSeenId)
{
    std::vector<ServerNotification> result;
    for (const auto &n : all) {
        if (n.app == u"photos" && n.id > lastSeenId)
            result.push_back(n);
    }
    std::sort(result.begin(), result.end(), [](const auto &a, const auto &b) { return a.id < b.id; });
    return result;
}

qint64 newestId(const std::vector<ServerNotification> &all, qint64 fallback)
{
    qint64 newest = fallback;
    for (const auto &n : all)
        newest = std::max(newest, n.id);
    return newest;
}

std::optional<QUrl> pushEndpoint(const QJsonObject &capabilitiesResponse)
{
    // Either the whole OCS response or its `ocs.data`.
    QJsonObject data = capabilitiesResponse;
    if (data.contains(u"ocs"))
        data = data.value(u"ocs").toObject().value(u"data").toObject();
    const QString text = data.value(u"capabilities")
                             .toObject()
                             .value(u"notify_push")
                             .toObject()
                             .value(u"endpoints")
                             .toObject()
                             .value(u"websocket")
                             .toString();
    const QUrl url(text);
    const QString scheme = url.scheme().toLower();
    if (!url.isValid() || (scheme != u"ws" && scheme != u"wss"))
        return std::nullopt;
    return url;
}

std::optional<PushEvent> parsePushMessage(const QString &message)
{
    const QString text = message.trimmed();
    if (text == u"notify_file")
        return PushEvent{PushEvent::Kind::FilesChanged, {}};
    if (text.startsWith(u"notify_file_id")) {
        PushEvent event{PushEvent::Kind::FilesChanged, {}};
        for (const auto &value : QJsonDocument::fromJson(text.mid(14).trimmed().toUtf8()).array())
            event.fileIds.append(value.toInteger());
        return event;
    }
    if (text == u"notify_activity")
        return PushEvent{PushEvent::Kind::Activity, {}};
    if (text == u"notify_notification")
        return PushEvent{PushEvent::Kind::Notification, {}};
    return std::nullopt;
}

} // namespace ncp::net::Notifications
