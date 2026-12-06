// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Notifications of the account shown (SPEC-2026-11-27 §5.5, §8.6, Apple §7.21), for QML: what
// core::NotificationWatcher reads from the server (the notifications list, the notify_push socket) becomes native
// notifications, and file changes a sync. A click opens On this day or the album. Photo content is hidden while the
// app is locked or when the setting says so. No network code here.

#pragma once

#include "core/Session.h"
#include "SessionBound.h"

#include <QQmlEngine>
#include <QTimer>

namespace ncp::core {
class NotificationWatcher;
}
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
    void setMode(const QString &mode);
    QString settingsKey() const;

    void emitSessionChanged() override { Q_EMIT sessionChanged(); }
    void sessionBound() override;
    QString m_mode = QStringLiteral("off");
    QTimer m_syncDebounce;
    /// The network side: the notifications list and the notify_push socket (core).
    core::NotificationWatcher *m_watcher = nullptr;
    platform::DesktopNotifier *m_notifier = nullptr;
};

} // namespace ncp::ui
