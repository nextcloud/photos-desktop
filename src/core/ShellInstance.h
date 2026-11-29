// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// win-shell: the single-instance start (SPEC §4.4) when many launches come at once. Explorer's "Upload to Nextcloud
// Photos" starts the app once per selected file; when the app is not running yet, all of them would find no instance
// and each would become one. A lock file (held by the instance for its lifetime; a dead holder's lock is taken over)
// decides who starts: the others wait until its local server answers and hand their arguments over.

#pragma once

#include <QLocalSocket>
#include <QLockFile>
#include <QString>

#include <memory>

namespace ncp::core::ShellInstance {

struct Start
{
    /// Connected to the running instance: hand the arguments over and quit.
    std::unique_ptr<QLocalSocket> socket;
    /// This process is the instance; keep the lock for the process's lifetime (null when the lock could not be taken
    /// and the wait ran out — the instance starts anyway, as before).
    std::unique_ptr<QLockFile> lock;
    bool isInstance() const { return !socket; }
};

/// The lock file of an instance's server name.
QString lockPath(const QString &serverName);

/// Connects to the running instance, or takes the lock to become it. While another process holds the lock (it is
/// starting), retries the connection for up to `waitMs`.
Start connectOrLock(const QString &serverName, int waitMs = 15000);

} // namespace ncp::core::ShellInstance
