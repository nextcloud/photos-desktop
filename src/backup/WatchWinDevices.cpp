// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "WatchWinDevices.h"

#ifdef Q_OS_WIN

#include <QMetaObject>
#include <QPointer>

#include <windows.h>
#include <cfgmgr32.h>

namespace ncp::backup {

namespace {
// GUID_DEVINTERFACE_VOLUME and GUID_DEVINTERFACE_WPD, spelled out so no extra SDK header is needed.
constexpr GUID volumeInterface = {0x53f5630d, 0xb6bf, 0x11d0, {0x94, 0xf2, 0x00, 0xa0, 0xc9, 0x1e, 0xfb, 0x8b}};
constexpr GUID portableInterface = {0x6ac27878, 0xa6fa, 0x4155, {0xba, 0x85, 0xf9, 0x8f, 0x49, 0x1d, 0x4f, 0x33}};

DWORD CALLBACK onNotification(HCMNOTIFICATION, PVOID context, CM_NOTIFY_ACTION action, PCM_NOTIFY_EVENT_DATA, DWORD)
{
    if (action == CM_NOTIFY_ACTION_DEVICEINTERFACEARRIVAL || action == CM_NOTIFY_ACTION_DEVICEINTERFACEREMOVAL) {
        // A system thread: only hand over to the object's (GUI) thread.
        auto *self = static_cast<WatchWinDevices *>(context);
        QMetaObject::invokeMethod(self, &WatchWinDevices::changed, Qt::QueuedConnection);
    }
    return ERROR_SUCCESS;
}

void *subscribe(const GUID &interfaceClass, WatchWinDevices *self)
{
    CM_NOTIFY_FILTER filter{};
    filter.cbSize = sizeof(filter);
    filter.FilterType = CM_NOTIFY_FILTER_TYPE_DEVICEINTERFACE;
    filter.u.DeviceInterface.ClassGuid = interfaceClass;
    HCMNOTIFICATION handle = nullptr;
    if (CM_Register_Notification(&filter, self, onNotification, &handle) != CR_SUCCESS)
        return nullptr;
    return handle;
}
} // namespace

WatchWinDevices::WatchWinDevices(QObject *parent)
    : WatchDevices(parent)
{
    m_volumes = subscribe(volumeInterface, this);
    m_portable = subscribe(portableInterface, this);
}

WatchWinDevices::~WatchWinDevices()
{
    // Unregistering waits for running callbacks, so none touches this object afterwards.
    if (m_volumes)
        CM_Unregister_Notification(static_cast<HCMNOTIFICATION>(m_volumes));
    if (m_portable)
        CM_Unregister_Notification(static_cast<HCMNOTIFICATION>(m_portable));
}

} // namespace ncp::backup

#endif
