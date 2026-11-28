// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Recursive folder watching with ReadDirectoryChangesW (Windows, SPEC §8.1.1): one handle per watched tree
// (`bWatchSubtree`), read on a thread of its own with overlapped I/O; a buffer overflow (the system dropped events)
// → `overflowed` (a full pass). Unverified: built by CI only.

#pragma once

#include "WatchBackend.h"

#ifdef Q_OS_WIN

#include <memory>
#include <vector>

namespace ncp::backup {

class WatchWindowsThread;

class WatchWindows : public WatchBackend
{
    Q_OBJECT
public:
    explicit WatchWindows(QObject *parent = nullptr);
    ~WatchWindows() override;

    bool watch(const QStringList &roots, const QStringList &excludedRoots) override;
    void stop() override;
    int watchCount() const override { return int(m_threads.size()); }

private:
    std::vector<std::unique_ptr<WatchWindowsThread>> m_threads;
};

} // namespace ncp::backup

#endif
