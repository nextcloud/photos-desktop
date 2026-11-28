// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "WatchDevices.h"

#if defined(NCP_HAVE_UDISKS2)
#include "WatchUdisks2.h"
#elif defined(Q_OS_WIN)
#include "WatchWinDevices.h"
#endif

namespace ncp::backup {

WatchDevices *WatchDevices::create(QObject *parent)
{
#if defined(NCP_HAVE_UDISKS2)
    auto *watcher = new WatchUdisks2(parent);
#elif defined(Q_OS_WIN)
    auto *watcher = new WatchWinDevices(parent);
#else
    Q_UNUSED(parent)
    WatchDevices *watcher = nullptr;
    return watcher;
#endif
#if defined(NCP_HAVE_UDISKS2) || defined(Q_OS_WIN)
    if (!watcher->isValid()) {
        delete watcher;
        return nullptr;
    }
    return watcher;
#endif
}

} // namespace ncp::backup
