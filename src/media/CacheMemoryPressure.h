// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The system running short of memory (Apple §18.2.4 on the desktops): macOS through a dispatch memory-pressure source,
// Windows through the low-memory resource notification, Linux through MemAvailable in /proc/meminfo (below 5 % of the
// memory a warning, below 2 % critical). Polled every few seconds where the system has no callback. One per process.

#pragma once

#include <QObject>

class QTimer;

namespace ncp::media {

class CacheMemoryPressure : public QObject
{
    Q_OBJECT
public:
    static CacheMemoryPressure *instance();

    /// Linux: the level for a share of available memory (pure, tested): -1 none, 0 warning, 1 critical.
    static int levelForAvailable(qint64 availableBytes, qint64 totalBytes);

Q_SIGNALS:
    /// 0: warning, 1: critical.
    void pressure(int level);

private:
    explicit CacheMemoryPressure(QObject *parent = nullptr);
    void poll();

    QTimer *m_timer = nullptr;
    int m_lastLevel = -1;
    void *m_native = nullptr;
};

} // namespace ncp::media
