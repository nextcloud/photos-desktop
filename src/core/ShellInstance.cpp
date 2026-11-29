// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ShellInstance.h"

#include <QDir>
#include <QElapsedTimer>
#include <QThread>

namespace ncp::core::ShellInstance {

QString lockPath(const QString &serverName)
{
    QString name = serverName;
    name.replace(u'/', u'_').replace(u'\\', u'_');
    return QDir(QDir::tempPath()).filePath(name + QStringLiteral(".lock"));
}

Start connectOrLock(const QString &serverName, int waitMs)
{
    Start start;
    QElapsedTimer elapsed;
    elapsed.start();
    auto lock = std::make_unique<QLockFile>(lockPath(serverName));
    // Only a holder that is no longer running makes the lock stale, never its age (the instance runs for days).
    lock->setStaleLockTime(0);
    for (int attempt = 0;; ++attempt) {
        auto socket = std::make_unique<QLocalSocket>();
        socket->connectToServer(serverName);
        if (socket->waitForConnected(attempt == 0 ? 300 : 1000)) {
            start.socket = std::move(socket);
            return start;
        }
        if (lock->tryLock(0)) {
            start.lock = std::move(lock);
            return start;
        }
        if (elapsed.elapsed() > waitMs)
            return start; // a holder that never answers: start anyway, as before the lock existed
        QThread::msleep(150);
    }
}

} // namespace ncp::core::ShellInstance
