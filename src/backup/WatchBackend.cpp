// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "WatchBackend.h"
#include "LocalFiles.h"

#if defined(Q_OS_LINUX)
#include "WatchInotify.h"
#elif defined(Q_OS_WIN)
#include "WatchWindows.h"
#endif

namespace ncp::backup {

WatchBackend *WatchBackend::create(QObject *parent)
{
    // NCP_WATCH=poll turns the native watchers off (to try the fallback).
    if (qEnvironmentVariable("NCP_WATCH") == u"poll")
        return nullptr;
#if defined(Q_OS_LINUX)
    return new WatchInotify(parent);
#elif defined(Q_OS_WIN)
    return new WatchWindows(parent);
#else
    Q_UNUSED(parent)
    return nullptr; // the Mac: QFileSystemWatcher (FolderWatcher)
#endif
}

bool WatchBackend::isRelevantName(const QString &fileName)
{
    return !fileName.isEmpty() && !LocalFiles::isExcludedFileName(fileName);
}

} // namespace ncp::backup
