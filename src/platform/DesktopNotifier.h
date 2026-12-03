// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Native notifications (SPEC-2026-11-27 §8.6): `org.freedesktop.Notifications` on Linux desktops (with a "default"
// action, so a click comes back), the system tray's balloon/toast elsewhere (`QSystemTrayIcon::showMessage`, the
// portable path; Windows toasts with actions through the AUMID are a later step).

#pragma once

#include <QHash>
#include <QObject>
#include <QPointer>

class QSystemTrayIcon;

namespace ncp::platform {

class DesktopNotifier : public QObject
{
    Q_OBJECT
public:
    explicit DesktopNotifier(QObject *parent = nullptr);
    ~DesktopNotifier() override;

    /// Shows a notification; `key` comes back in `activated` when it is clicked.
    void show(const QString &title, const QString &body, const QString &key);

Q_SIGNALS:
    void activated(const QString &key);

private Q_SLOTS:
    void actionInvoked(uint id, const QString &action);

private:
    bool showOnBus(const QString &title, const QString &body, const QString &key);
    /// linux-polish: the system tray's balloon, also when no notification server answered on the bus.
    void showOnTray(const QString &title, const QString &body, const QString &key);
    QHash<uint, QString> m_keys;
    QPointer<QSystemTrayIcon> m_tray;
    QString m_lastKey;
    [[maybe_unused]] bool m_listening = false;
};

} // namespace ncp::platform
