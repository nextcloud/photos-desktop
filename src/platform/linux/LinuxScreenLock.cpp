// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "LinuxScreenLock.h"

#include <QDBusConnection>

using namespace Qt::StringLiterals;

namespace ncp::platform {

LinuxScreenLock::LinuxScreenLock(QObject *context, std::function<void()> onLocked)
    : QObject(context)
    , m_onLocked(std::move(onLocked))
{
}

bool LinuxScreenLock::watch(QObject *context, std::function<void()> onLocked)
{
    auto bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return false;
    auto *watcher = new LinuxScreenLock(context, std::move(onLocked));
    const bool freedesktop = bus.connect(QString(), u"/org/freedesktop/ScreenSaver"_s, u"org.freedesktop.ScreenSaver"_s,
                                         u"ActiveChanged"_s, watcher, SLOT(activeChanged(bool)));
    const bool gnome = bus.connect(QString(), u"/org/gnome/ScreenSaver"_s, u"org.gnome.ScreenSaver"_s, u"ActiveChanged"_s,
                                   watcher, SLOT(activeChanged(bool)));
    return freedesktop || gnome;
}

void LinuxScreenLock::activeChanged(bool active)
{
    if (active && m_onLocked)
        m_onLocked();
}

} // namespace ncp::platform
