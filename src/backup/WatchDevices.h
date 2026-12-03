// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// System notifications that a camera, card or phone may have arrived or gone (SPEC §7.18), so the device list does
// not wait for the next poll: UDisks2 over D-Bus on Linux (`WatchUdisks2`: block devices and file systems added,
// removed or mounted; DeviceWatcher then looks for a DCIM folder), `CM_Register_Notification` for volumes and
// portable devices on Windows (`WatchWinDevices`). Elsewhere (the Mac) the DeviceWatcher polls only.

#pragma once

#include <QObject>

namespace ncp::backup {

class WatchDevices : public QObject
{
    Q_OBJECT
public:
    using QObject::QObject;
    /// The notifier of this platform, or null when there is none (or the system service is not reachable).
    static WatchDevices *create(QObject *parent);

Q_SIGNALS:
    void changed();
};

} // namespace ncp::backup
