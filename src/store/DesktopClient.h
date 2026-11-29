// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The Nextcloud desktop sync client's copies of the user's files (SPEC §5.6), read read-only and defensively: its
// configuration `nextcloud.cfg` (accounts and sync folders) and each sync folder's journal `.sync_*.db` (SQLite,
// opened read-only, never written). Every read can fail; that only means "no desktop client copy".
//
// Journal format (nextcloud/desktop `src/common/syncjournaldb.cpp`): table `metadata` with `path` (relative to the
// sync folder), `type` (`ItemType` of `src/csync/csync.h`: 0 file, 4 virtual file, 5 virtual file to download,
// 6 file to dehydrate), `md5` (the ETag, "called md5 for compatibility"), `fileid` (the server's `oc:id`: the file
// id, zero-padded to 8 digits, followed by the instance id). With suffix virtual files a placeholder's path ends in
// `.nextcloud` (older: `.owncloud`). Folders are stored per account in the groups `Folders`,
// `FoldersWithPlaceholders` or `Multifolders` with `localPath`, `targetPath`, `journalPath`, `paused`,
// `virtualFilesMode` (`src/gui/folder.cpp`, `FolderDefinition::save`).

#pragma once

#include "model/Model.h"

#include <QList>
#include <QString>

#include <optional>

namespace ncp::store::DesktopClient {

struct SyncFolder
{
    /// Local folder, with a trailing "/".
    QString localPath;
    /// Remote folder below the user's root, starting and ending with "/" (`/` for everything).
    QString targetPath;
    /// Absolute path of the journal.
    QString journalPath;
    QString virtualFilesMode;
    bool paused = false;
    bool operator==(const SyncFolder &) const = default;
};

struct ClientAccount
{
    QString serverUrl;
    QString userId;
    QString loginName;
    QString displayName;
    QList<SyncFolder> folders;
};

/// Where the desktop client keeps `nextcloud.cfg` on this system (`NCP_DESKTOP_CLIENT_CFG` names another file, for tests).
QString defaultConfigPath();
/// Accounts and their sync folders; empty when the file is missing or unreadable.
QList<ClientAccount> readConfig(const QString &configPath);
/// The sync folders of the account with this server and user (scheme and trailing "/" are not compared).
QList<SyncFolder> foldersFor(const QList<ClientAccount> &accounts, const QString &serverUrl, const QString &userId);

struct JournalEntry
{
    QString path;
    QString etag;
    int type = 0;
    FileId fileId = 0;
};
/// The journal row of a file id; nothing when the journal can't be read or has none.
std::optional<JournalEntry> lookup(const QString &journalPath, FileId fileId);
/// The numeric file id at the start of an `oc:id` (`00000042ocabc123` → 42).
FileId numericFileId(const QString &ocId);
/// A virtual-file placeholder's name (suffix mode).
bool isPlaceholderName(const QString &path);
/// Whether the local file has its data (not a placeholder of the OS's cloud-file API; reading it would not make the
/// client download it).
bool isHydrated(const QString &localFile);

/// The local copies of one account's files.
class Copies
{
public:
    Copies() = default;
    explicit Copies(QList<SyncFolder> folders);
    /// Reads the default configuration for an account.
    static Copies forAccount(const QString &serverUrl, const QString &userId, const QString &configPath = {});

    bool isEmpty() const { return m_folders.isEmpty(); }
    const QList<SyncFolder> &folders() const { return m_folders; }
    /// The local path of a file of the user's tree (`item.path` starts with "/"): when it lies in a sync folder, the
    /// journal knows its id, the local file exists, has its data and the journal's ETag equals the item's.
    /// Thread-safe (opens the journal for each call).
    QString localCopy(const MediaItem &item) const;

private:
    static QString unjournaledCopy(const SyncFolder &folder, const MediaItem &item); // server-verify
    QList<SyncFolder> m_folders;
};

} // namespace ncp::store::DesktopClient
