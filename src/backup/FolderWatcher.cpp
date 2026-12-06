// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "FolderWatcher.h"
#include "LocalFiles.h"
#include "WatchBackend.h"

#include <QtConcurrent/QtConcurrentRun>

namespace ncp::backup {

FolderWatcher::FolderWatcher(QObject *parent)
    : QObject(parent)
{
    // Copies arrive as many events; one pass after things went quiet.
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(3000);
    connect(&m_debounce, &QTimer::timeout, this, &FolderWatcher::changed);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] {
        m_debounce.start();
        // New subfolders need watches of their own: one look after things went quiet, not one per event.
        m_rebuild.start();
    });
    m_rebuild.setSingleShot(true);
    m_rebuild.setInterval(3500);
    connect(&m_rebuild, &QTimer::timeout, this, &FolderWatcher::rebuild);
    m_rescan.setInterval(rescanMinutes * 60 * 1000);
    connect(&m_rescan, &QTimer::timeout, this, &FolderWatcher::changed);
    m_daily.setInterval(24 * 3600 * 1000);
    connect(&m_daily, &QTimer::timeout, this, &FolderWatcher::changed);
    m_daily.start();

    m_native = WatchBackend::create(this);
    if (m_native) {
        connect(m_native, &WatchBackend::changed, this, [this] { m_debounce.start(); });
        connect(m_native, &WatchBackend::overflowed, this, [this] { m_debounce.start(); });
        connect(m_native, &WatchBackend::limitReached, this, &FolderWatcher::fallBack);
    }
}

void FolderWatcher::fallBack()
{
    // The native watcher cannot cover everything (watch limit): per-folder watches and periodic rescans from now on.
    m_nativeFailed = true;
    if (m_native)
        m_native->stop();
    m_nativeActive = false;
    rebuild();
    Q_EMIT changed();
}

void FolderWatcher::setRoots(const QStringList &roots, const QStringList &excludedRoots)
{
    if (roots == m_roots && excludedRoots == m_excluded)
        return;
    m_roots = roots;
    m_excluded = excludedRoots;
    if (m_native && !m_nativeFailed) {
        m_nativeActive = m_native->watch(m_roots, m_excluded);
        if (m_nativeActive) {
            if (!m_watcher.directories().isEmpty())
                m_watcher.removePaths(m_watcher.directories());
            m_polling = false;
            m_rescan.stop();
            return;
        }
        m_nativeFailed = true; // the limit was hit at once: rescans
    }
    rebuild();
}

void FolderWatcher::rebuild()
{
    if (m_nativeActive)
        return; // the native watcher follows new subfolders itself
    // Listing the folders reads the disk (slow for big trees, network drives, disks that have to spin up): on a worker
    // thread, one walk at a time. The watches are changed back on this object's thread (`applyWalk`).
    if (m_walking) {
        m_walkAgain = true;
        return;
    }
    m_walking = true;
    m_walkAgain = false;
    QtConcurrent::run([roots = m_roots, excluded = m_excluded] {
        Walk walk;
        walk.roots = roots;
        walk.excluded = excluded;
        for (const auto &root : roots) {
            const QStringList folders = LocalFiles::folders(root, excluded, perFolderLimit + 1);
            if (folders.size() > perFolderLimit) {
                walk.polling = true;
                walk.wanted.append(root); // At least new files at the top level are noticed at once.
            } else {
                walk.wanted += folders;
            }
        }
        return walk;
    }).then(this, [this](const Walk &walk) {
        m_walking = false;
        // Asked again meanwhile (other roots, more new folders): that walk's answer is the one to use.
        if (m_walkAgain || walk.roots != m_roots || walk.excluded != m_excluded) {
            rebuild();
            return;
        }
        applyWalk(walk);
    });
}

void FolderWatcher::applyWalk(const Walk &walk)
{
    if (m_nativeActive)
        return;
    const QStringList current = m_watcher.directories();
    QStringList remove;
    for (const auto &folder : current) {
        if (!walk.wanted.contains(folder))
            remove.append(folder);
    }
    if (!remove.isEmpty())
        m_watcher.removePaths(remove);
    QStringList add;
    for (const auto &folder : walk.wanted) {
        if (!current.contains(folder))
            add.append(folder);
    }
    if (!add.isEmpty()) {
        m_watcher.addPaths(add);
        // New folders next to watched ones: what was put into them before they were watched is found by a pass. (The
        // first watches of all need none: the model starts a pass with them.)
        if (!current.isEmpty())
            m_debounce.start();
    }
    m_polling = walk.polling;
    if (walk.polling && !m_rescan.isActive())
        m_rescan.start();
    else if (!walk.polling)
        m_rescan.stop();
}

} // namespace ncp::backup
