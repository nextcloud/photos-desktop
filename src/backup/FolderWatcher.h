// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Notices changes in the watched folders (SPEC §7.17.1). Linux and Windows watch natively and recursively
// (`WatchBackend`: inotify, ReadDirectoryChangesW); when that is not possible (the inotify watch limit) and on the
// Mac, QFileSystemWatcher watches each folder of small trees and big trees are rescanned periodically. Every source is
// rescanned daily, and lost events (queue overflow) start a pass.
//
// Lives on one thread (the GUI's). The folders of the fallback are listed on a worker thread; their watches are set
// when that is done, so `watchedFolders()` and `isPolling()` follow `setRoots()` a moment later.

#pragma once

#include <QFileSystemWatcher>
#include <QObject>
#include <QStringList>
#include <QTimer>

namespace ncp::backup {

class WatchBackend;

class FolderWatcher : public QObject
{
    Q_OBJECT
public:
    explicit FolderWatcher(QObject *parent = nullptr);

    /// Trees with more folders than this are not watched per folder but rescanned every `rescanMinutes`.
    static constexpr int perFolderLimit = 400;
    static constexpr int rescanMinutes = 15;

    void setRoots(const QStringList &roots, const QStringList &excludedRoots);
    QStringList watchedFolders() const { return m_watcher.directories(); }
    bool isPolling() const { return m_polling; }
    /// Whether the platform's recursive watcher (inotify, ReadDirectoryChangesW) is in use.
    bool isNative() const { return m_nativeActive; }

Q_SIGNALS:
    /// Something changed (debounced): time for a pass.
    void changed();

private:
    /// What a walk of the roots found (made on a worker thread).
    struct Walk
    {
        QStringList roots;
        QStringList excluded;
        /// Folders to watch one by one.
        QStringList wanted;
        bool polling = false;
    };
    /// Starts a walk of the roots on a worker thread; its result goes to `applyWalk`.
    void rebuild();
    void applyWalk(const Walk &walk);
    void fallBack();
    WatchBackend *m_native = nullptr;
    bool m_nativeActive = false;
    bool m_nativeFailed = false;
    QFileSystemWatcher m_watcher;
    QTimer m_debounce;
    QTimer m_rebuild;
    bool m_walking = false;
    bool m_walkAgain = false;
    QTimer m_rescan;
    QTimer m_daily;
    QStringList m_roots;
    QStringList m_excluded;
    bool m_polling = false;
};

} // namespace ncp::backup
