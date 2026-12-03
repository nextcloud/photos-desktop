// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Recursive folder watching with ReadDirectoryChangesW (Windows, SPEC §7.17.1): one handle per watched tree
// (`bWatchSubtree`), read on a thread of its own with overlapped I/O; a buffer overflow (the system dropped events)
// → `overflowed` (a full pass). win-verify: run on GitHub's Windows runners by tests/test_win_watch.cpp.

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
    /// win-verify: the size of the change buffer of trees watched from now on (default 64 KiB, the most network shares
    /// take; tests use a small one to provoke an overflow).
    void setBufferSize(int bytes) { m_bufferBytes = bytes; }
    /// win-verify (tests): a pause after each read, so that the system's buffer fills as it would on a busy machine.
    void setReadDelayForTesting(int milliseconds) { m_readDelay = milliseconds; }

private:
    std::vector<std::unique_ptr<WatchWindowsThread>> m_threads;
    int m_bufferBytes = 64 * 1024;
    int m_readDelay = 0;
};

} // namespace ncp::backup

#endif
