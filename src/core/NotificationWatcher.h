// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Watches one account's server for news (SPEC-2026-11-27 §5.5, §8.6, Apple §7.21): the notifications list, polled
// every 5 minutes with an ETag, and with the server's notify_push app one WebSocket that says when files changed or a
// notification arrived (the list is then polled every 30 minutes only, for what the socket missed). The network side
// of ui::NotificationCenter, which shows what arrives and asks the session to sync. Requests run on the global thread
// pool with a cancel token: `stop()` (another account, signed out, the app quits) ends the one that is waiting.

#pragma once

#include "net/Client.h"
#include "net/Notifications.h"

#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QUrl>

class QWebSocket;

namespace ncp::core {

class NotificationWatcher : public QObject
{
    Q_OBJECT

public:
    struct Timing
    {
        int pollMs = 5 * 60 * 1000;
        /// With the socket up, a slow poll still catches what the socket missed.
        int pushPollMs = 30 * 60 * 1000;
        /// The first look at the list after `start`.
        int firstFetchMs = 5000;
        int requestTimeoutMs = 30'000;
        /// Seconds before the socket is tried again after it closed, by the number of failures.
        QList<int> reconnectSeconds{5, 30, 120, 600};
    };

    explicit NotificationWatcher(QObject *parent = nullptr);
    ~NotificationWatcher() override;

    /// Watches this account from now on (whatever was watched before is stopped). `notifications`: the server has
    /// the notifications app; `push`: it has notify_push; `lastSeenId`: the newest notification already shown, -1
    /// when this account was never looked at (what is listed then is old news and is not reported).
    void start(const net::ServerConnection &connection, bool notifications, bool push, qint64 lastSeenId);
    void stop();
    /// Reads the list now (a click on "check", a push message, tests).
    void fetchNow();

    /// "push", "polling" or "off".
    QString mode() const { return m_mode; }
    qint64 lastSeenId() const { return m_lastSeenId; }
    bool fetching() const { return m_fetching; }
    void setTiming(const Timing &timing) { m_timing = timing; }
    /// Whether this build can use notify_push (Qt WebSockets).
    static bool pushSupported();

Q_SIGNALS:
    void modeChanged(const QString &mode);
    /// Notifications of the Photos app that are newer than the last one seen.
    void arrived(const std::vector<ncp::net::Notifications::ServerNotification> &notifications);
    /// The newest notification id changed: keep it for the next start.
    void lastSeenChanged(qint64 id);
    /// notify_push: files of the account changed on the server.
    void filesChanged();

private:
    void setMode(const QString &mode);
    void fetch();
    void connectPush();
    void pushMessage(const QString &text);
    void pushClosed();

    Timing m_timing;
    net::ServerConnection m_connection;
    bool m_notifications = false;
    bool m_running = false;
    QString m_mode = QStringLiteral("off");
    QTimer m_poll;
    QTimer m_first;
    QTimer m_reconnect;
    QString m_etag;
    qint64 m_lastSeenId = -1;
    bool m_fetching = false;
    /// Ends the requests of the account watched now; a new one per `start`.
    net::CancelTokenPtr m_cancel;
    QPointer<QWebSocket> m_socket;
    QUrl m_endpoint;
    bool m_authenticated = false;
    int m_pushFailures = 0;
    quint64 m_generation = 0;
};

} // namespace ncp::core
