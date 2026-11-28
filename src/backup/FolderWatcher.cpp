// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "FolderWatcher.h"
#include "LocalFiles.h"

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
        // New subfolders need watches of their own.
        QTimer::singleShot(3500, this, &FolderWatcher::rebuild);
    });
    m_rescan.setInterval(rescanMinutes * 60 * 1000);
    connect(&m_rescan, &QTimer::timeout, this, &FolderWatcher::changed);
    m_daily.setInterval(24 * 3600 * 1000);
    connect(&m_daily, &QTimer::timeout, this, &FolderWatcher::changed);
    m_daily.start();
}

void FolderWatcher::setRoots(const QStringList &roots, const QStringList &excludedRoots)
{
    if (roots == m_roots && excludedRoots == m_excluded)
        return;
    m_roots = roots;
    m_excluded = excludedRoots;
    rebuild();
}

void FolderWatcher::rebuild()
{
    QStringList wanted;
    bool polling = false;
    for (const auto &root : m_roots) {
        const QStringList folders = LocalFiles::folders(root, m_excluded, perFolderLimit + 1);
        if (folders.size() > perFolderLimit) {
            polling = true;
            wanted.append(root); // At least new files at the top level are noticed at once.
        } else {
            wanted += folders;
        }
    }
    const QStringList current = m_watcher.directories();
    QStringList remove;
    for (const auto &folder : current) {
        if (!wanted.contains(folder))
            remove.append(folder);
    }
    if (!remove.isEmpty())
        m_watcher.removePaths(remove);
    QStringList add;
    for (const auto &folder : wanted) {
        if (!current.contains(folder))
            add.append(folder);
    }
    if (!add.isEmpty())
        m_watcher.addPaths(add);
    m_polling = polling;
    if (polling && !m_rescan.isActive())
        m_rescan.start();
    else if (!polling)
        m_rescan.stop();
}

} // namespace ncp::backup
