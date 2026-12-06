// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "WatchInotify.h"

#ifdef Q_OS_LINUX

#include "LocalFiles.h"

#include <QDir>
#include <QFile>
#include <QLoggingCategory>
#include <QSocketNotifier>
#include <QtConcurrent/QtConcurrentRun>

#include <cerrno>
#include <climits>
#include <cstring>
#include <sys/inotify.h>
#include <unistd.h>

Q_LOGGING_CATEGORY(lcWatchInotify, "ncp.watch.inotify")

namespace ncp::backup {

namespace {
constexpr uint32_t folderMask = IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO | IN_CLOSE_WRITE | IN_DELETE_SELF |
                                IN_MOVE_SELF | IN_ONLYDIR;
}

WatchInotify::WatchInotify(QObject *parent)
    : WatchBackend(parent)
{
}

WatchInotify::~WatchInotify()
{
    stop();
}

void WatchInotify::stop()
{
    delete m_notifier;
    m_notifier = nullptr;
    if (m_fd >= 0)
        ::close(m_fd); // closing the descriptor removes every watch
    m_fd = -1;
    m_paths.clear();
    m_limitHit = false;
    ++m_generation; // walks still on their way belong to the watches that were just removed
}

bool WatchInotify::watch(const QStringList &roots, const QStringList &excludedRoots)
{
    stop();
    m_excluded = excludedRoots;
    if (roots.isEmpty())
        return true;
    m_fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (m_fd < 0) {
        qCWarning(lcWatchInotify) << "inotify_init1 failed:" << std::strerror(errno);
        return false;
    }
    // The roots themselves at once; the folders below them are listed on a worker thread (`addTreeLater`) and watched
    // when that is done. The limit running out then is reported with `limitReached`.
    for (const auto &root : roots) {
        if (!addOne(root)) {
            qCInfo(lcWatchInotify) << "the inotify watch limit is reached; rescanning instead";
            stop();
            return false;
        }
    }
    m_notifier = new QSocketNotifier(m_fd, QSocketNotifier::Read, this);
    connect(m_notifier, &QSocketNotifier::activated, this, &WatchInotify::readEvents);
    for (const auto &root : roots)
        addTreeLater(root);
    return true;
}

bool WatchInotify::addOne(const QString &folder)
{
    const QByteArray path = QFile::encodeName(folder);
    const int wd = inotify_add_watch(m_fd, path.constData(), folderMask);
    if (wd < 0) {
        if (errno == ENOSPC) // fs.inotify.max_user_watches
            return false;
        // Gone meanwhile, or not readable: nothing to watch there.
        return true;
    }
    m_paths.insert(wd, folder);
    return true;
}

void WatchInotify::addTreeLater(const QString &folder)
{
    // Listing a tree reads the disk (slow for big trees and network mounts): on a worker thread, which touches nothing
    // of this object. The watches are added back on this object's thread, which alone uses `m_fd` and `m_paths`.
    const quint64 generation = m_generation;
    QtConcurrent::run([folder, excluded = m_excluded] {
        return LocalFiles::folders(folder, excluded, INT_MAX);
    }).then(this, [this, folder, generation](const QStringList &folders) {
        if (generation != m_generation || m_fd < 0 || m_limitHit)
            return; // stopped or started anew meanwhile
        for (const auto &sub : folders) {
            if (sub != folder && !addOne(sub)) {
                qCInfo(lcWatchInotify) << "the inotify watch limit is reached; rescanning instead";
                m_limitHit = true;
                Q_EMIT limitReached();
                return;
            }
        }
        // What arrived below these folders while they were listed was not seen by a watch: a pass finds it.
        Q_EMIT changed();
    });
}

void WatchInotify::readEvents()
{
    // Each read returns whole events; NAME_MAX + 1 per event at most.
    alignas(struct inotify_event) char buffer[64 * (sizeof(struct inotify_event) + NAME_MAX + 1)];
    bool relevant = false;
    for (;;) {
        const ssize_t length = ::read(m_fd, buffer, sizeof(buffer));
        if (length <= 0)
            break; // EAGAIN: all read
        for (ssize_t offset = 0; offset < length;) {
            const auto *event = reinterpret_cast<const struct inotify_event *>(buffer + offset);
            offset += ssize_t(sizeof(struct inotify_event) + event->len);
            if (event->mask & IN_Q_OVERFLOW) {
                Q_EMIT overflowed();
                continue;
            }
            if (event->mask & IN_IGNORED) {
                m_paths.remove(event->wd); // the folder was removed or unmounted
                continue;
            }
            const QString folder = m_paths.value(event->wd);
            if (folder.isEmpty())
                continue;
            const QString name = event->len > 0 ? QFile::decodeName(event->name) : QString();
            if ((event->mask & IN_ISDIR) && (event->mask & (IN_CREATE | IN_MOVED_TO))) {
                // A new folder (or one moved in): watch it and what is in it already.
                const QString path = QDir(folder).filePath(name);
                if (!LocalFiles::isExcludedFolderName(name) && !m_limitHit) {
                    if (addOne(path)) {
                        addTreeLater(path);
                    } else {
                        m_limitHit = true;
                        Q_EMIT limitReached();
                    }
                }
                relevant = true;
                continue;
            }
            if (event->mask & (IN_DELETE_SELF | IN_MOVE_SELF)) {
                relevant = true;
                continue;
            }
            if (name.isEmpty() || isRelevantName(name))
                relevant = true;
        }
    }
    if (relevant)
        Q_EMIT changed();
}

} // namespace ncp::backup

#endif
