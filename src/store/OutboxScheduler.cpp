// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "OutboxScheduler.h"

namespace ncp::store::OutboxScheduler {

QList<qint64> pick(const QList<Entry> &pending, const QSet<qint64> &running, int maxConcurrent)
{
    QList<qint64> result;
    int capacity = maxConcurrent - int(running.size());
    QSet<FileId> filesSeen;
    QSet<QString> albumsSeen;
    QSet<QString> albumsChanged; // structural operations seen
    for (const Entry &entry : pending) {
        if (capacity <= 0)
            break;
        bool blocked = entry.fileId != 0 && filesSeen.contains(entry.fileId);
        for (const QString &album : entry.albums) {
            if (albumsChanged.contains(album) || (entry.albumStructural && albumsSeen.contains(album)))
                blocked = true;
        }
        if (!blocked && entry.due && !running.contains(entry.id)) {
            result.append(entry.id);
            --capacity;
        }
        // Everything queued earlier holds back what comes later for its file or album, sent or not.
        if (entry.fileId != 0)
            filesSeen.insert(entry.fileId);
        for (const QString &album : entry.albums) {
            albumsSeen.insert(album);
            if (entry.albumStructural)
                albumsChanged.insert(album);
        }
    }
    return result;
}

} // namespace ncp::store::OutboxScheduler
