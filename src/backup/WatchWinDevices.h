// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Device arrival and removal on Windows (SPEC §7.18): `CM_Register_Notification` for the volume and the portable-device
// (WPD) interface classes. The callback runs on a system thread and only queues `changed` to the GUI thread.
// Unverified: built by CI only.

#pragma once

#include "WatchDevices.h"

#ifdef Q_OS_WIN

namespace ncp::backup {

class WatchWinDevices : public WatchDevices
{
    Q_OBJECT
public:
    explicit WatchWinDevices(QObject *parent = nullptr);
    ~WatchWinDevices() override;
    bool isValid() const { return m_volumes || m_portable; }

private:
    void *m_volumes = nullptr;  // HCMNOTIFICATION
    void *m_portable = nullptr; // HCMNOTIFICATION
};

} // namespace ncp::backup

#endif
