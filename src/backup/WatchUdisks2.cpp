// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "WatchUdisks2.h"

#ifdef NCP_HAVE_UDISKS2

#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QLoggingCategory>

Q_LOGGING_CATEGORY(lcWatchUdisks2, "ncp.watch.udisks2")

using namespace Qt::StringLiterals;

namespace ncp::backup {

namespace {
const QString service = u"org.freedesktop.UDisks2"_s;
const QString root = u"/org/freedesktop/UDisks2"_s;
} // namespace

WatchUdisks2::WatchUdisks2(QObject *parent)
    : WatchDevices(parent)
{
    QDBusConnection bus = QDBusConnection::systemBus();
    if (!bus.isConnected() || !bus.interface())
        return;
    // UDisks2 is D-Bus activated: it need not run yet, but it must be known.
    const auto activatable = bus.interface()->activatableServiceNames().value();
    const auto running = bus.interface()->registeredServiceNames().value();
    if (!activatable.contains(service) && !running.contains(service)) {
        qCInfo(lcWatchUdisks2) << "UDisks2 is not available; devices are found by polling";
        return;
    }
    const QString manager = u"org.freedesktop.DBus.ObjectManager"_s;
    const bool added = bus.connect(service, root, manager, u"InterfacesAdded"_s, this, SLOT(onObjectsChanged(QDBusMessage)));
    const bool removed = bus.connect(service, root, manager, u"InterfacesRemoved"_s, this, SLOT(onObjectsChanged(QDBusMessage)));
    // Any object of the service (an empty path matches every path).
    bus.connect(service, QString(), u"org.freedesktop.DBus.Properties"_s, u"PropertiesChanged"_s, this,
                SLOT(onPropertiesChanged(QDBusMessage)));
    m_valid = added && removed;
}

void WatchUdisks2::onObjectsChanged(const QDBusMessage &message)
{
    // Every block device, partition and file system: DeviceWatcher looks (cheap) whether a DCIM folder came with it.
    Q_UNUSED(message)
    Q_EMIT changed();
}

void WatchUdisks2::onPropertiesChanged(const QDBusMessage &message)
{
    const auto arguments = message.arguments();
    if (!arguments.isEmpty() && arguments.first().toString() == u"org.freedesktop.UDisks2.Filesystem")
        Q_EMIT changed(); // mounted or unmounted (MountPoints)
}

} // namespace ncp::backup

#endif
