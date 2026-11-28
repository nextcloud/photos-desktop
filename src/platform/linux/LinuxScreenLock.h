// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The screen lock on Linux desktops (SPEC §10 "on screen lock"): `ActiveChanged(true)` of the screen saver interface
// that KDE (org.freedesktop.ScreenSaver) and GNOME (org.gnome.ScreenSaver) send on the session bus.
// Compile-checked only on the development Mac; unverified on a Linux desktop.

#pragma once

#include <QObject>

#include <functional>

namespace ncp::platform {

class LinuxScreenLock : public QObject
{
    Q_OBJECT
public:
    /// Watches both interfaces; `onLocked` runs on `context`'s thread. False when there is no session bus.
    static bool watch(QObject *context, std::function<void()> onLocked);

private Q_SLOTS:
    void activeChanged(bool active);

private:
    explicit LinuxScreenLock(QObject *context, std::function<void()> onLocked);
    std::function<void()> m_onLocked;
};

} // namespace ncp::platform
