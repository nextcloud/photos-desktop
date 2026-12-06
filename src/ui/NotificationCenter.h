// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Notifications of the account shown (SPEC-2026-11-27 §5.5, §8.6, Apple §7.21): with the server's notify_push app one
// WebSocket (file changes → sync, new notifications → fetch), otherwise the notifications list polled every 5 minutes
// with an ETag. New `photos` notifications become native notifications; a click opens On this day or the album. Photo
// content is hidden while the app is locked or when the setting says so.

#pragma once

#include "core/Session.h"
#include "SessionBound.h"

#include <QPointer>
#include <QQmlEngine>
#include <QTimer>

class QWebSocket;

namespace ncp::platform {
class DesktopNotifier;
}

namespace ncp::ui {

class NotificationCenter : public QObject, public SessionBound
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    /// "push", "polling" or "off".
    Q_PROPERTY(QString mode READ mode NOTIFY modeChanged)

public:
    explicit NotificationCenter(QObject *parent = nullptr);
    ~NotificationCenter() override;

    QString mode() const { return m_mode; }

    /// Fetches the notifications now (automation, tests).
    Q_INVOKABLE void fetchNow();

Q_SIGNALS:
    void sessionChanged();
    void modeChanged();
    /// A notification was clicked: `objectType` "onthisday" (objectId: the day) or an album's.
    void activated(const QString &objectType, const QString &objectId);

private:
    void restart();
    void stop();
    void setMode(const QString &mode);
    void fetch();
    void connectPush(const QUrl &endpoint);
    void pushMessage(const QString &text);
    void pushClosed();
    QString settingsKey() const;

    void emitSessionChanged() override { Q_EMIT sessionChanged(); }
    void sessionBound() override;
    QString m_mode = QStringLiteral("off");
    QTimer m_poll;
    QTimer m_syncDebounce;
    QTimer m_reconnect;
    QString m_etag;
    qint64 m_lastSeenId = -1;
    bool m_fetching = false;
    QPointer<QWebSocket> m_socket;
    QUrl m_endpoint;
    bool m_authenticated = false;
    int m_pushFailures = 0;
    platform::DesktopNotifier *m_notifier = nullptr;
    quint64 m_generation = 0;
};

} // namespace ncp::ui
