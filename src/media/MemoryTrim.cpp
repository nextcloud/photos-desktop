// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "MemoryTrim.h"

#include <QDeadlineTimer>
#include <QMutex>
#include <QThreadPool>

#if defined(Q_OS_MACOS)
#include <malloc/malloc.h>
#elif defined(Q_OS_LINUX) && defined(__GLIBC__)
#include <malloc.h>
#elif defined(Q_OS_WIN)
#include <malloc.h>
#endif

#include <atomic>

namespace ncp::media::MemoryTrim {

namespace {
std::atomic<bool> g_running{false};
QMutex g_mutex;
QDeadlineTimer g_next; // guarded by g_mutex
} // namespace

long long now()
{
#if defined(Q_OS_MACOS)
    return static_cast<long long>(malloc_zone_pressure_relief(nullptr, 0));
#elif defined(Q_OS_LINUX) && defined(__GLIBC__)
    malloc_trim(0);
    return 0;
#elif defined(Q_OS_WIN)
    _heapmin();
    return 0;
#else
    return 0;
#endif
}

void soon()
{
    {
        QMutexLocker lock(&g_mutex);
        if (!g_next.hasExpired())
            return;
        g_next = QDeadlineTimer(2000);
    }
    if (g_running.exchange(true))
        return;
    QThreadPool::globalInstance()->start([] {
        now();
        g_running = false;
    });
}

} // namespace ncp::media::MemoryTrim
