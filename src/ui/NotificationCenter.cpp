// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "NotificationCenter.h"

#include "AppLockController.h"
#include "net/Client.h"
#include "net/Notifications.h"
#include "platform/DesktopNotifier.h"

#include <QLoggingCategory>
#include <QSettings>
#include <QtConcurrent/QtConcurrentRun>

#ifdef NCP_HAVE_WEBSOCKETS
#include <QNetworkRequest>
#include <QWebSocket>
#endif

Q_LOGGING_CATEGORY(lcNotifications, "ncp.ui.notifications")

using namespace Qt::StringLiterals;

namespace ncp::ui {

namespace {
constexpr int pollInterval = 5 * 60 * 1000;
/// With the socket up, a slow poll still catches what the socket missed.
[[maybe_unused]] constexpr int pushPollInterval = 30 * 60 * 1000;
constexpr int backoff[] = {5, 30, 120, 600};

struct FetchResult
{
    int status = 0;
    QString etag;
    QByteArray body;
};
} // namespace

NotificationCenter::NotificationCenter(QObject *parent)
    : QObject(parent)
    , m_notifier(new platform::DesktopNotifier(this))
{
    m_poll.setInterval(pollInterval);
    connect(&m_poll, &QTimer::timeout, this, &NotificationCenter::fetch);
    m_syncDebounce.setSingleShot(true);
    m_syncDebounce.setInterval(3000);
    connect(&m_syncDebounce, &QTimer::timeout, this, [this] {
        if (m_session)
            m_session->syncNow();
    });
    m_reconnect.setSingleShot(true);
    connect(&m_reconnect, &QTimer::timeout, this, [this] {
        if (m_endpoint.isValid())
            connectPush(m_endpoint);
    });
    connect(m_notifier, &platform::DesktopNotifier::activated, this, [this](const QString &key) {
        Q_EMIT activated(key.section(u'\n', 0, 0), key.section(u'\n', 1));
    });
}

NotificationCenter::~NotificationCenter()
{
    stop();
}

void NotificationCenter::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    m_session = session;
    Q_EMIT sessionChanged();
    restart();
}

void NotificationCenter::setMode(const QString &mode)
{
    if (m_mode == mode)
        return;
    m_mode = mode;
    qCInfo(lcNotifications) << "notifications:" << mode;
    Q_EMIT modeChanged();
}

QString NotificationCenter::settingsKey() const
{
    // Per account; the id has spaces and slashes.
    return u"notifications/"_s + QString::fromLatin1(QUrl::toPercentEncoding(m_session->accountId())) + u"/lastSeenId"_s;
}

void NotificationCenter::stop()
{
    ++m_generation;
    m_poll.stop();
    m_reconnect.stop();
    m_etag.clear();
    m_endpoint = QUrl();
    m_authenticated = false;
#ifdef NCP_HAVE_WEBSOCKETS
    if (m_socket) {
        m_socket->disconnect(this);
        m_socket->abort();
        m_socket->deleteLater();
    }
#endif
}

void NotificationCenter::restart()
{
    stop();
    if (!m_session || m_session->signedOut()) {
        setMode(u"off"_s);
        return;
    }
    const auto &features = m_session->features();
    const bool notifications = features.has(ServerFeature::Notifications);
    m_lastSeenId = QSettings().value(settingsKey(), -1).toLongLong();
    if (notifications) {
        setMode(u"polling"_s);
        m_poll.start(pollInterval);
        QTimer::singleShot(5000, this, &NotificationCenter::fetch);
    } else {
        setMode(u"off"_s);
    }
#ifdef NCP_HAVE_WEBSOCKETS
    if (features.has(ServerFeature::NotifyPush)) {
        const auto connection = m_session->connection();
        const auto generation = m_generation;
        QtConcurrent::run([connection]() -> std::optional<QUrl> {
            try {
                const auto data = net::OcsClient(connection).request("GET", u"ocs/v2.php/cloud/capabilities"_s);
                return net::Notifications::pushEndpoint(data.toObject());
            } catch (const std::exception &) {
                return std::nullopt;
            }
        }).then(this, [this, generation](std::optional<QUrl> endpoint) {
            if (generation != m_generation || !endpoint)
                return;
            m_endpoint = *endpoint;
            connectPush(m_endpoint);
        });
    }
#endif
}

void NotificationCenter::fetchNow()
{
    fetch();
}

void NotificationCenter::fetch()
{
    if (!m_session || m_fetching || !m_session->features().has(ServerFeature::Notifications))
        return;
    m_fetching = true;
    const auto connection = m_session->connection();
    const QString etag = m_etag;
    const auto generation = m_generation;
    QtConcurrent::run([connection, etag] {
        FetchResult result;
        net::Request request;
        QUrlQuery query;
        query.addQueryItem(u"format"_s, u"json"_s);
        request.url = connection.url(u"ocs/v2.php/apps/notifications/api/v2/notifications"_s, query);
        request.headers = connection.standardHeaders();
        request.header("Accept", "application/json");
        if (!etag.isEmpty())
            request.header("If-None-Match", etag.toUtf8());
        request.timeoutMs = 30'000;
        try {
            const auto response = net::HttpClient::forCurrentThread().send(request);
            result.status = response.status;
            result.etag = QString::fromUtf8(response.header("etag"));
            result.body = response.data;
        } catch (const net::NetworkError &) {
            result.status = 0;
        }
        return result;
    }).then(this, [this, generation](const FetchResult &result) {
        m_fetching = false;
        if (generation != m_generation || !m_session)
            return;
        if (result.status == 304 || result.status < 200 || result.status >= 300) {
            qCDebug(lcNotifications) << "notifications: status" << result.status;
            return;
        }
        if (!result.etag.isEmpty())
            m_etag = result.etag;
        const auto all = net::Notifications::parse(result.body);
        const qint64 newest = net::Notifications::newestId(all, std::max<qint64>(m_lastSeenId, 0));
        // The first time: what is there is old news.
        if (m_lastSeenId >= 0) {
            auto *lock = AppLockController::instance();
            const bool hide = lock->locked() || lock->hideNotificationContent();
            for (const auto &n : net::Notifications::newForPhotos(all, m_lastSeenId)) {
                const QString title = hide ? tr("Nextcloud Photos") : n.subject;
                const QString body = hide ? tr("You have a new notification.") : n.message;
                m_notifier->show(title, body, n.objectType + u'\n' + n.objectId);
            }
        }
        qCInfo(lcNotifications) << "notifications:" << all.size() << "listed, newest" << newest;
        m_lastSeenId = newest;
        QSettings().setValue(settingsKey(), m_lastSeenId);
    });
}

void NotificationCenter::connectPush(const QUrl &endpoint)
{
#ifdef NCP_HAVE_WEBSOCKETS
    if (!m_session)
        return;
    if (m_socket) {
        m_socket->disconnect(this);
        m_socket->abort();
        m_socket->deleteLater();
    }
    m_authenticated = false;
    m_socket = new QWebSocket(QString(), QWebSocketProtocol::VersionLatest, this);
    connect(m_socket, &QWebSocket::connected, this, [this] {
        const auto &connection = m_session->connection();
        m_socket->sendTextMessage(connection.loginName.isEmpty() ? connection.userId : connection.loginName);
        m_socket->sendTextMessage(connection.appPassword);
    });
    connect(m_socket, &QWebSocket::textMessageReceived, this, &NotificationCenter::pushMessage);
    connect(m_socket, &QWebSocket::disconnected, this, &NotificationCenter::pushClosed);
    QNetworkRequest request(endpoint);
    request.setHeader(QNetworkRequest::UserAgentHeader, net::userAgent());
    m_socket->open(request);
#else
    Q_UNUSED(endpoint)
#endif
}

void NotificationCenter::pushMessage(const QString &text)
{
#ifdef NCP_HAVE_WEBSOCKETS
    if (!m_authenticated) {
        if (text.startsWith(u"err")) {
            // The server refused the login: not tried again; polling goes on.
            qCWarning(lcNotifications) << "notify_push refused the login";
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
            m_poll.setInterval(pushPollInterval);
        }
        return;
    }
    const auto event = net::Notifications::parsePushMessage(text);
    if (!event)
        return;
    switch (event->kind) {
    case net::Notifications::PushEvent::Kind::FilesChanged: m_syncDebounce.start(); break;
    case net::Notifications::PushEvent::Kind::Notification: fetch(); break;
    case net::Notifications::PushEvent::Kind::Activity: break;
    }
#else
    Q_UNUSED(text)
#endif
}

void NotificationCenter::pushClosed()
{
    m_authenticated = false;
    m_poll.setInterval(pollInterval);
    if (m_session && m_session->features().has(ServerFeature::Notifications))
        setMode(u"polling"_s);
    if (!m_endpoint.isValid())
        return;
    const int wait = backoff[std::min(m_pushFailures, int(std::size(backoff)) - 1)];
    ++m_pushFailures;
    m_reconnect.start(wait * 1000);
}

} // namespace ncp::ui
