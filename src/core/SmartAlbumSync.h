// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// create-finish: the account's smart albums shared with the user's other devices and the Apple app (Apple §16.4,
// Apple §16.4.1) through `/.nextcloud-photos/smart-albums.json` (`domain::SmartAlbumList`). After each sync (at most
// every 2 minutes) and shortly after a smart album was saved, renamed or deleted here: this device's albums are
// compared with the list as last merged (changes are stamped, deletions become tombstones), the server's file is read,
// both are merged record by record and the result is written with `If-Match` (or `If-None-Match: *` for a new file;
// the folder is made on 404/409), read again and merged again when another device wrote in between (412). The merged
// list then updates the `smartAlbum` table; an album changed here while the sync ran is left for the next one. The
// list as last merged and the file's ETag are kept beside the database (`<database>.smart-albums.json`), so changes
// made offline are sent later. Records are written back as read unless changed here, so rules and fields of the
// Apple app (ratings, flags, focal lengths …) stay intact. Ported in spirit from photos-apple:
// PhotosCore/Organize/OrganizeModel.swift (sync), PhotosNetworking/Photos/AppDataFiles.swift.

#pragma once

#include "Session.h"
#include "domain/SmartAlbumList.h"

#include <QDateTime>
#include <QObject>
#include <QPointer>
#include <QTimer>

namespace ncp::core {

class SmartAlbumSync : public QObject
{
    Q_OBJECT

public:
    /// The account's syncer, created on first use as a child of the session.
    static SmartAlbumSync *of(Session *session);

    /// Syncs now (`force`) or when the last sync is more than 2 minutes old.
    void sync(bool force = false);
    bool syncing() const { return m_syncing; }
    QString lastError() const { return m_error; }

    /// The result of one exchange with the server.
    struct FileResult
    {
        bool ok = false;
        domain::SmartAlbumList list;
        QString etag;
        QString error;
        /// The file was written.
        bool wrote = false;
    };
    /// Reads, merges and writes the server's file (blocking; for a worker thread).
    static FileResult exchange(const net::ServerConnection &connection, const domain::SmartAlbumList &local, double now);

Q_SIGNALS:
    void synced();

private:
    explicit SmartAlbumSync(Session *session);
    QString stateFile() const;
    void load();
    void persist() const;
    void finished(const FileResult &result, const domain::SmartAlbumList &sent, const std::vector<domain::SmartAlbumRow> &snapshot);

    QPointer<Session> m_session;
    domain::SmartAlbumList m_known;
    QString m_etag;
    bool m_syncing = false;
    bool m_again = false;
    bool m_retryPending = false;
    QDateTime m_lastSync;
    QString m_error;
    QTimer m_changeTimer;
};

} // namespace ncp::core
