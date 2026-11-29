// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "CacheMemoryPressure.h"

#include <QCoreApplication>
#include <QFile>
#include <QTimer>

#if defined(Q_OS_MACOS)
#include <dispatch/dispatch.h>
#elif defined(Q_OS_WIN)
#include <windows.h>
#endif

using namespace Qt::StringLiterals;

namespace ncp::media {

namespace {
#if defined(Q_OS_MACOS)
void macPressure(void *context)
{
    auto *source = static_cast<dispatch_source_t>(context);
    const unsigned long flags = dispatch_source_get_data(source);
    const int level = (flags & DISPATCH_MEMORYPRESSURE_CRITICAL) ? 1 : (flags & DISPATCH_MEMORYPRESSURE_WARN) ? 0 : -1;
    if (level >= 0)
        QMetaObject::invokeMethod(CacheMemoryPressure::instance(), "pressure", Qt::QueuedConnection, Q_ARG(int, level));
}
#endif
} // namespace

CacheMemoryPressure *CacheMemoryPressure::instance()
{
    static CacheMemoryPressure *monitor = new CacheMemoryPressure(QCoreApplication::instance());
    return monitor;
}

int CacheMemoryPressure::levelForAvailable(qint64 availableBytes, qint64 totalBytes)
{
    if (totalBytes <= 0 || availableBytes < 0)
        return -1;
    if (availableBytes * 50 < totalBytes)
        return 1;
    if (availableBytes * 20 < totalBytes)
        return 0;
    return -1;
}

CacheMemoryPressure::CacheMemoryPressure(QObject *parent)
    : QObject(parent)
{
#if defined(Q_OS_MACOS)
    dispatch_source_t source = dispatch_source_create(DISPATCH_SOURCE_TYPE_MEMORYPRESSURE, 0,
                                                      DISPATCH_MEMORYPRESSURE_WARN | DISPATCH_MEMORYPRESSURE_CRITICAL,
                                                      dispatch_get_global_queue(QOS_CLASS_UTILITY, 0));
    if (source) {
        dispatch_set_context(source, source);
        dispatch_source_set_event_handler_f(source, macPressure);
        dispatch_resume(source);
        m_native = source;
    }
#else
#if defined(Q_OS_WIN)
    m_native = CreateMemoryResourceNotification(LowMemoryResourceNotification);
#endif
    m_timer = new QTimer(this);
    m_timer->setInterval(5000);
    connect(m_timer, &QTimer::timeout, this, &CacheMemoryPressure::poll);
    m_timer->start();
#endif
}

bool CacheMemoryPressure::hasSystemSource() const
{
#if defined(Q_OS_LINUX)
    return QFile::exists(u"/proc/meminfo"_s);
#else
    return m_native != nullptr;
#endif
}

void CacheMemoryPressure::poll()
{
    const int level = currentLevel();
    // Only a change (or a worse level) is told: the caches give back once per episode.
    if (level >= 0 && level > m_lastLevel)
        Q_EMIT pressure(level);
    m_lastLevel = level;
}

int CacheMemoryPressure::currentLevel() const
{
    int level = -1;
#if defined(Q_OS_WIN)
    BOOL low = FALSE;
    if (m_native && QueryMemoryResourceNotification(static_cast<HANDLE>(m_native), &low) && low)
        level = 0;
#elif defined(Q_OS_LINUX)
    QFile file(u"/proc/meminfo"_s);
    if (file.open(QIODevice::ReadOnly)) {
        qint64 total = -1, available = -1;
        const auto lines = file.readAll().split('\n');
        for (const QByteArray &line : lines) {
            const auto value = [&line] { return line.simplified().split(' ').value(1).toLongLong() * 1024; };
            if (line.startsWith("MemTotal:"))
                total = value();
            else if (line.startsWith("MemAvailable:"))
                available = value();
        }
        level = levelForAvailable(available, total);
    }
#endif
    return level;
}

} // namespace ncp::media
