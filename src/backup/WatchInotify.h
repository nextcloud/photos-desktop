// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Recursive folder watching with inotify (Linux, SPEC §7.17.1): one watch per folder, added for new subfolders as they
// appear. `fs.inotify.max_user_watches` running out (ENOSPC) → `limitReached` and FolderWatcher rescans instead;
// `IN_Q_OVERFLOW` → `overflowed` (a full pass).
//
// Lives on one thread (the GUI's): the inotify descriptor and the watch list are used there only. The folders below a
// root or a new folder are listed on a worker thread and watched when that is done.

#pragma once

#include "WatchBackend.h"

#ifdef Q_OS_LINUX

#include <QHash>
#include <QSet>

class QSocketNotifier;

namespace ncp::backup {

class WatchInotify : public WatchBackend
{
    Q_OBJECT
public:
    explicit WatchInotify(QObject *parent = nullptr);
    ~WatchInotify() override;

    bool watch(const QStringList &roots, const QStringList &excludedRoots) override;
    void stop() override;
    int watchCount() const override { return int(m_paths.size()); }

private:
    /// Lists the folders below `folder` on a worker thread and watches them when that is done (`limitReached` when
    /// the watch limit is hit then). `folder` itself is watched by the caller (`addOne`).
    void addTreeLater(const QString &folder);
    /// Watches one folder; false when the watch limit was hit.
    bool addOne(const QString &folder);
    void readEvents();

    int m_fd = -1;
    QSocketNotifier *m_notifier = nullptr;
    QHash<int, QString> m_paths; // watch descriptor → folder
    QStringList m_excluded;
    bool m_limitHit = false;
    /// Counts `stop()`: a walk that was started before the last one is dropped.
    quint64 m_generation = 0;
};

} // namespace ncp::backup

#endif
