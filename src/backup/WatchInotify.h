// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Recursive folder watching with inotify (Linux, SPEC §7.17.1): one watch per folder, added for new subfolders as they
// appear. `fs.inotify.max_user_watches` running out (ENOSPC) → `limitReached` and FolderWatcher rescans instead;
// `IN_Q_OVERFLOW` → `overflowed` (a full pass).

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
    /// Adds watches for `folder` and the folders below it; false when the watch limit was hit.
    bool addTree(const QString &folder);
    bool addOne(const QString &folder);
    void readEvents();

    int m_fd = -1;
    QSocketNotifier *m_notifier = nullptr;
    QHash<int, QString> m_paths; // watch descriptor → folder
    QStringList m_excluded;
    bool m_limitHit = false;
};

} // namespace ncp::backup

#endif
