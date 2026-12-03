// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Notifications without a push proxy (SPEC-2026-11-27 §5.5): the notifications app's OCS list (polled with an ETag) and
// the messages of the `notify_push` WebSocket. Only `app == "photos"` notifications are the app's business (Apple
// §7.21). Ported from photos-apple: PhotosNetworking/Push/NotifyPush.swift (the protocol part).

#pragma once

#include <QJsonObject>
#include <QList>
#include <QString>
#include <QUrl>

#include <optional>
#include <vector>

namespace ncp::net::Notifications {

struct ServerNotification
{
    qint64 id = 0;
    QString app;
    QString objectType;
    QString objectId;
    QString subject;
    QString message;
    QString link;
    QString datetime;
};

/// The `ocs.data` list of `GET /ocs/v2.php/apps/notifications/api/v2/notifications` (JSON body).
std::vector<ServerNotification> parse(const QByteArray &body);
/// The new notifications this app shows: `app == "photos"`, newer than `lastSeenId`, oldest first.
std::vector<ServerNotification> newForPhotos(const std::vector<ServerNotification> &all, qint64 lastSeenId);
/// The largest id in the list (or `fallback`).
qint64 newestId(const std::vector<ServerNotification> &all, qint64 fallback);

/// The WebSocket endpoint the server announces (`capabilities.notify_push.endpoints.websocket`, ws or wss).
std::optional<QUrl> pushEndpoint(const QJsonObject &capabilitiesResponse);

struct PushEvent
{
    enum class Kind { FilesChanged, Activity, Notification };
    Kind kind = Kind::FilesChanged;
    /// The changed files when the server sends their ids (`notify_file_id`), else empty.
    QList<qint64> fileIds;
};
/// One message of the socket, nothing for what the app does not use.
std::optional<PushEvent> parsePushMessage(const QString &message);

} // namespace ncp::net::Notifications
