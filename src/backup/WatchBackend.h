// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Native recursive folder watching for the backup (SPEC §7.17.1): inotify on Linux (`WatchInotify`),
// ReadDirectoryChangesW on Windows (`WatchWindows`). The Mac keeps QFileSystemWatcher (FolderWatcher's own path).
// A backend only says "something changed"; the backup pass walks and compares anyway. When it cannot watch everything
// (inotify's watch limit, a lost event queue) it says so and FolderWatcher falls back to periodic rescans.

#pragma once

#include <QObject>
#include <QStringList>

namespace ncp::backup {

class WatchBackend : public QObject
{
    Q_OBJECT
public:
    using QObject::QObject;

    /// Watches `roots` with their subfolders (not the excluded ones). False when it cannot (then nothing is watched).
    virtual bool watch(const QStringList &roots, const QStringList &excludedRoots) = 0;
    virtual void stop() = 0;
    /// Folders (inotify) or trees (Windows) watched now.
    virtual int watchCount() const = 0;

    /// The backend for this platform, or null (the Mac, or a platform without one).
    static WatchBackend *create(QObject *parent);
    /// Whether an event about this name is worth a pass (temporary and partial files are not).
    static bool isRelevantName(const QString &fileName);

Q_SIGNALS:
    /// Something below a root changed (FolderWatcher debounces).
    void changed();
    /// Events were lost (queue overflow): a full pass is needed.
    void overflowed();
    /// The system's limit of watches is reached: FolderWatcher falls back to rescans.
    void limitReached();
};

} // namespace ncp::backup
