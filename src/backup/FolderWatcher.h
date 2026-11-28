// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Notices changes in the watched folders (SPEC §8.1.1). QFileSystemWatcher is not recursive and does not scale to
// big trees (one handle per folder; inotify's watch limit), so it watches each folder of small trees and big trees
// are rescanned periodically; every source is rescanned daily. Follow-ups: ReadDirectoryChangesW (Windows, one
// recursive handle) and fanotify/inotify with watch-limit handling (Linux).

#pragma once

#include <QFileSystemWatcher>
#include <QObject>
#include <QStringList>
#include <QTimer>

namespace ncp::backup {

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

Q_SIGNALS:
    /// Something changed (debounced): time for a pass.
    void changed();

private:
    void rebuild();
    QFileSystemWatcher m_watcher;
    QTimer m_debounce;
    QTimer m_rescan;
    QTimer m_daily;
    QStringList m_roots;
    QStringList m_excluded;
    bool m_polling = false;
};

} // namespace ncp::backup
