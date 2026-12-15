// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "NotificationWatcher.h"

#include <QLoggingCategory>
#include <QtConcurrent/QtConcurrentRun>
#include <QUrlQuery>

#ifdef NCP_HAVE_WEBSOCKETS
#include <QNetworkRequest>
#include <QWebSocket>
#endif

Q_LOGGING_CATEGORY(lcNotificationWatcher, "ncp.notifications")

using namespace Qt::StringLiterals;

namespace ncp::core {

namespace {
struct FetchResult
{
    int status = 0;
    QString etag;
    QByteArray body;
};
} // namespace

NotificationWatcher::NotificationWatcher(QObject *parent) : QObject(parent)
{
    connect(&m_poll, &QTimer::timeout, this, &NotificationWatcher::fetch);
    m_first.setSingleShot(true);
    connect(&m_first, &QTimer::timeout, this, &NotificationWatcher::fetch);
    m_reconnect.setSingleShot(true);
    connect(&m_reconnect, &QTimer::timeout, this, [this] {
        if (m_endpoint.isValid())
            connectPush();
    });
}

NotificationWatcher::~NotificationWatcher()
{
    stop();
}

bool NotificationWatcher::pushSupported()
{
#ifdef NCP_HAVE_WEBSOCKETS
    return true;
#else
    return false;
#endif
}

void NotificationWatcher::setMode(const QString &mode)
{
    if (m_mode == mode)
        return;
    m_mode = mode;
    qCInfo(lcNotificationWatcher) << "notifications:" << mode;
    Q_EMIT modeChanged(mode);
}

void NotificationWatcher::stop()
{
    ++m_generation;
    m_running = false;
    // The request that waits for the server ends; its answer would be dropped anyway (the generation).
    if (m_cancel)
        m_cancel->cancel();
    m_cancel.reset();
    m_fetching = false;
    m_poll.stop();
    m_first.stop();
    m_reconnect.stop();
    m_etag.clear();
    m_endpoint = QUrl();
    m_authenticated = false;
#ifdef NCP_HAVE_WEBSOCKETS
    if (m_socket) {
        m_socket->disconnect(this);
        m_socket->abort();
        m_socket->deleteLater();
        m_socket = nullptr;
    }
#endif
}

void NotificationWatcher::start(const net::ServerConnection &connection, bool notifications, bool push,
                                qint64 lastSeenId)
{
    stop();
    m_connection = connection;
    m_notifications = notifications;
    m_lastSeenId = lastSeenId;
    m_pushFailures = 0;
    m_cancel = std::make_shared<net::CancelToken>();
    m_running = true;
    if (notifications) {
        setMode(u"polling"_s);
        m_poll.start(m_timing.pollMs);
        m_first.start(m_timing.firstFetchMs);
    } else {
        setMode(u"off"_s);
    }
#ifdef NCP_HAVE_WEBSOCKETS
    if (push) {
        // Where the socket is: the capabilities say.
        const auto cancel = m_cancel;
        const auto generation = m_generation;
        QtConcurrent::run([connection, cancel]() -> std::optional<QUrl> {
            try {
                const auto data = net::OcsClient(connection, cancel).request("GET", u"ocs/v2.php/cloud/capabilities"_s);
                return net::Notifications::pushEndpoint(data.toObject());
            } catch (const std::exception &) {
                return std::nullopt;
            }
        }).then(this, [this, generation](std::optional<QUrl> endpoint) {
            if (generation != m_generation || !endpoint)
                return;
            m_endpoint = *endpoint;
            connectPush();
        });
    }
#else
    Q_UNUSED(push)
#endif
}

void NotificationWatcher::fetchNow()
{
    fetch();
}

void NotificationWatcher::fetch()
{
    if (!m_running || m_fetching || !m_notifications)
        return;
    m_fetching = true;
    const auto connection = m_connection;
    const QString etag = m_etag;
    const auto generation = m_generation;
    const auto cancel = m_cancel;
    const int timeoutMs = m_timing.requestTimeoutMs;
    QtConcurrent::run([connection, etag, cancel, timeoutMs] {
        FetchResult result;
        net::Request request;
        QUrlQuery query;
        query.addQueryItem(u"format"_s, u"json"_s);
        request.url = connection.url(u"ocs/v2.php/apps/notifications/api/v2/notifications"_s, query);
        request.headers = connection.standardHeaders();
        request.header("Accept", "application/json");
        if (!etag.isEmpty())
            request.header("If-None-Match", etag.toUtf8());
        request.timeoutMs = timeoutMs;
        try {
            const auto response = net::HttpClient::forCurrentThread().send(request, cancel);
            result.status = response.status;
            result.etag = QString::fromUtf8(response.header("etag"));
            result.body = response.data;
        } catch (const net::NetworkError &) {
            result.status = 0;
        }
        return result;
    }).then(this, [this, generation](const FetchResult &result) {
        if (generation != m_generation)
            return; // another account since (its own fetch may be running: `m_fetching` is its)
        m_fetching = false;
        if (result.status == 304 || result.status < 200 || result.status >= 300) {
            qCDebug(lcNotificationWatcher) << "notifications: status" << result.status;
            return;
        }
        if (!result.etag.isEmpty())
            m_etag = result.etag;
        const auto all = net::Notifications::parse(result.body);
        const qint64 newest = net::Notifications::newestId(all, std::max<qint64>(m_lastSeenId, 0));
        // The first time: what is there is old news.
        if (m_lastSeenId >= 0) {
            const auto fresh = net::Notifications::newForPhotos(all, m_lastSeenId);
            if (!fresh.empty())
                Q_EMIT arrived(fresh);
        }
        qCInfo(lcNotificationWatcher) << "notifications:" << all.size() << "listed, newest" << newest;
        if (newest != m_lastSeenId) {
            m_lastSeenId = newest;
            Q_EMIT lastSeenChanged(newest);
        }
    });
}

void NotificationWatcher::connectPush()
{
#ifdef NCP_HAVE_WEBSOCKETS
    if (!m_running)
        return;
    if (m_socket) {
        m_socket->disconnect(this);
        m_socket->abort();
        m_socket->deleteLater();
    }
    m_authenticated = false;
    m_socket = new QWebSocket(QString(), QWebSocketProtocol::VersionLatest, this);
    connect(m_socket, &QWebSocket::connected, this, [this] {
        m_socket->sendTextMessage(m_connection.loginName.isEmpty() ? m_connection.userId : m_connection.loginName);
        m_socket->sendTextMessage(m_connection.appPassword);
    });
    connect(m_socket, &QWebSocket::textMessageReceived, this, &NotificationWatcher::pushMessage);
    connect(m_socket, &QWebSocket::disconnected, this, &NotificationWatcher::pushClosed);
    QNetworkRequest request(m_endpoint);
    request.setHeader(QNetworkRequest::UserAgentHeader, net::userAgent());
    m_socket->open(request);
#endif
}

void NotificationWatcher::pushMessage(const QString &text)
{
#ifdef NCP_HAVE_WEBSOCKETS
    if (!m_authenticated) {
        if (text.startsWith(u"err")) {
            // The server refused the login: not tried again; polling goes on.
            qCWarning(lcNotificationWatcher) << "notify_push refused the login";
            m_endpoint = QUrl();
            m_socket->close();
            return;
        }
        if (text.trimmed() == u"authenticated") {
            m_authenticated = true;
            m_pushFailures = 0;
            // Ids of the changed files where the server knows the request; older ones ignore it.
            m_socket->sendTextMessage(u"listen notify_file_id"_s);
            setMode(u"push"_s);
            m_poll.setInterval(m_timing.pushPollMs);
        }
        return;
    }
    const auto event = net::Notifications::parsePushMessage(text);
    if (!event)
        return;
    switch (event->kind) {
    case net::Notifications::PushEvent::Kind::FilesChanged:
        Q_EMIT filesChanged();
        break;
    case net::Notifications::PushEvent::Kind::Notification:
        fetch();
        break;
    case net::Notifications::PushEvent::Kind::Activity:
        break;
    }
#else
    Q_UNUSED(text)
#endif
}

void NotificationWatcher::pushClosed()
{
    m_authenticated = false;
    m_poll.setInterval(m_timing.pollMs);
    if (m_running)
        setMode(m_notifications ? u"polling"_s : u"off"_s);
    if (!m_endpoint.isValid() || m_timing.reconnectSeconds.isEmpty())
        return;
    const int wait =
        m_timing.reconnectSeconds.value(std::min<qsizetype>(m_pushFailures, m_timing.reconnectSeconds.size() - 1));
    ++m_pushFailures;
    m_reconnect.start(wait * 1000);
}

} // namespace ncp::core
