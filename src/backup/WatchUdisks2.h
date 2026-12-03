// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// UDisks2 on the system bus (Linux, SPEC §7.18): `InterfacesAdded`/`InterfacesRemoved` of the object manager (a block
// device or file system came or went) and `PropertiesChanged` of `org.freedesktop.UDisks2.Filesystem` (it was
// mounted or unmounted, `MountPoints`) wake the DeviceWatcher.

#pragma once

#include "WatchDevices.h"

#ifdef NCP_HAVE_UDISKS2

class QDBusMessage;

namespace ncp::backup {

class WatchUdisks2 : public WatchDevices
{
    Q_OBJECT
public:
    explicit WatchUdisks2(QObject *parent = nullptr);
    /// Whether UDisks2 is on the bus and the signals are connected.
    bool isValid() const { return m_valid; }

private Q_SLOTS:
    void onObjectsChanged(const QDBusMessage &message);
    void onPropertiesChanged(const QDBusMessage &message);

private:
    bool m_valid = false;
};

} // namespace ncp::backup

#endif
