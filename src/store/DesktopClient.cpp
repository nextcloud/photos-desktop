// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "DesktopClient.h"

#include "Sqlite.h"

#include <sqlite3.h>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QSettings>
#include <QTimeZone>
#include <QUrl>

#include <cmath>

#if defined(Q_OS_WIN)
#include <windows.h>
#elif defined(Q_OS_MACOS)
#include <sys/stat.h>
#endif

Q_LOGGING_CATEGORY(lcDesktopClient, "ncp.desktopclient")

using namespace Qt::StringLiterals;

namespace ncp::store::DesktopClient {

namespace {

/// Server identity without the scheme: lower-case host, port, path without a trailing "/".
QString serverKey(const QString &url)
{
    const QUrl parsed(url.trimmed());
    QString key = parsed.host().toLower();
    if (parsed.port() > 0)
        key += u':' + QString::number(parsed.port());
    QString path = parsed.path();
    while (path.endsWith(u'/'))
        path.chop(1);
    return key + path;
}

QString withSlashes(QString path, bool leading)
{
    path.replace(u'\\', u'/');
    if (leading && !path.startsWith(u'/'))
        path.prepend(u'/');
    if (!path.endsWith(u'/'))
        path += u'/';
    return path;
}

QString stripQuotes(QString etag)
{
    etag = etag.trimmed();
    if (etag.startsWith(u"W/"))
        etag = etag.mid(2);
    if (etag.size() >= 2 && etag.startsWith(u'"') && etag.endsWith(u'"'))
        etag = etag.mid(1, etag.size() - 2);
    return etag;
}

/// The journal of a folder: `journalPath` (relative to the folder, or absolute), else the only `.sync_*.db` in it.
QString journalFile(const QString &localPath, const QString &journalPath)
{
    if (!journalPath.isEmpty())
        return QDir::isAbsolutePath(journalPath) ? journalPath : QDir(localPath).filePath(journalPath);
    const auto found = QDir(localPath).entryList({u".sync_*.db"_s, u"._sync_*.db"_s}, QDir::Files | QDir::Hidden);
    return found.size() == 1 ? QDir(localPath).filePath(found.first()) : QString();
}

} // namespace

QString defaultConfigPath()
{
    // server-verify: one place for the path (the session's local copies, backup, the login's account offer).
    if (const QString overridden = qEnvironmentVariable("NCP_DESKTOP_CLIENT_CFG"); !overridden.isEmpty())
        return overridden;
#if defined(Q_OS_WIN)
    return qEnvironmentVariable("APPDATA") + u"/Nextcloud/nextcloud.cfg"_s;
#elif defined(Q_OS_MACOS)
    return QDir::homePath() + u"/Library/Preferences/Nextcloud/nextcloud.cfg"_s;
#else
    // Inside Flatpak XDG_CONFIG_HOME is the sandbox's own folder; the client's folder is shared at ~/.config/Nextcloud
    // (finish-arg `xdg-config/Nextcloud:ro`).
    const QString xdg = qEnvironmentVariable("XDG_CONFIG_HOME");
    const bool flatpak = qEnvironmentVariableIsSet("FLATPAK_ID") || QFileInfo::exists(u"/.flatpak-info"_s);
    return (xdg.isEmpty() || flatpak ? QDir::homePath() + u"/.config"_s : xdg) + u"/Nextcloud/nextcloud.cfg"_s;
#endif
}

QList<ClientAccount> readConfig(const QString &configPath)
{
    QList<ClientAccount> result;
    if (configPath.isEmpty() || !QFileInfo(configPath).isReadable())
        return result;
    QSettings settings(configPath, QSettings::IniFormat);
    settings.beginGroup(u"Accounts"_s);
    for (const auto &group : settings.childGroups()) {
        bool numeric = false;
        group.toInt(&numeric);
        if (!numeric)
            continue;
        ClientAccount account;
        settings.beginGroup(group);
        account.serverUrl = settings.value(u"url"_s).toString();
        // server-verify: accounts of Login Flow v2 (every current client) have `webflow_user` instead of `http_user`,
        // and the client 4.x writes `displayName` (older ones `display_name`).
        account.loginName = settings.value(u"http_user"_s, settings.value(u"webflow_user"_s)).toString();
        account.userId = settings.value(u"dav_user"_s, account.loginName).toString();
        if (account.loginName.isEmpty())
            account.loginName = account.userId;
        account.displayName = settings.value(u"displayName"_s, settings.value(u"display_name"_s, account.userId)).toString();
        for (const auto &section : {u"Folders"_s, u"FoldersWithPlaceholders"_s, u"Multifolders"_s}) {
            settings.beginGroup(section);
            for (const auto &alias : settings.childGroups()) {
                settings.beginGroup(alias);
                SyncFolder folder;
                const QString local = settings.value(u"localPath"_s).toString();
                if (!local.isEmpty()) {
                    folder.localPath = withSlashes(QDir::fromNativeSeparators(local), false);
                    folder.targetPath = withSlashes(settings.value(u"targetPath"_s, u"/"_s).toString(), true);
                    folder.journalPath = journalFile(folder.localPath, settings.value(u"journalPath"_s).toString());
                    folder.virtualFilesMode = settings.value(u"virtualFilesMode"_s, u"off"_s).toString();
                    folder.paused = settings.value(u"paused"_s).toBool();
                    if (!account.folders.contains(folder))
                        account.folders.append(folder);
                }
                settings.endGroup();
            }
            settings.endGroup();
        }
        settings.endGroup();
        if (!account.serverUrl.isEmpty())
            result.append(account);
    }
    return result;
}

QList<SyncFolder> foldersFor(const QList<ClientAccount> &accounts, const QString &serverUrl, const QString &userId)
{
    const QString key = serverKey(serverUrl);
    QList<SyncFolder> folders;
    for (const auto &account : accounts) {
        if (serverKey(account.serverUrl) != key)
            continue;
        if (account.userId.compare(userId, Qt::CaseInsensitive) != 0 &&
            account.loginName.compare(userId, Qt::CaseInsensitive) != 0)
            continue;
        folders += account.folders;
    }
    return folders;
}

FileId numericFileId(const QString &ocId)
{
    qsizetype digits = 0;
    while (digits < ocId.size() && ocId.at(digits).isDigit())
        ++digits;
    return digits == 0 ? 0 : ocId.left(digits).toLongLong();
}

namespace {

enum class JournalRead { Found, Missing, Unreadable };

JournalRead readJournal(const QString &journalPath, FileId fileId, JournalEntry *found)
{
    // Never let opening create anything: the journal must exist.
    if (journalPath.isEmpty() || fileId <= 0 || !QFileInfo(journalPath).isFile())
        return JournalRead::Missing;
    try {
        Database db(journalPath, Database::Mode::ReadOnly);
        // server-verify: a running client holds its journal in EXCLUSIVE locking mode; waiting for it is pointless.
        sqlite3_busy_timeout(db.handle(), 100);
        // `fileid` is indexed; the padded id is a prefix, so a range finds it. Longer ids that share the prefix are
        // sorted out by their numeric part.
        const QString padded = QStringLiteral("%1").arg(fileId, 8, 10, QLatin1Char('0'));
        auto statement = db.prepare(u"SELECT path, md5, type, fileid FROM metadata WHERE fileid >= ? AND fileid < ?"_s);
        statement.bindAll({padded, padded + u'~'});
        while (statement.step()) {
            const QString ocId = statement.text(3);
            if (numericFileId(ocId) != fileId)
                continue;
            *found = JournalEntry{statement.text(0), stripQuotes(statement.text(1)), statement.integer(2), fileId};
            return JournalRead::Found;
        }
    } catch (const SqlError &error) {
        qCDebug(lcDesktopClient) << "journal not readable:" << error.message();
        return JournalRead::Unreadable;
    }
    return JournalRead::Missing;
}

} // namespace

std::optional<JournalEntry> lookup(const QString &journalPath, FileId fileId)
{
    JournalEntry entry;
    if (readJournal(journalPath, fileId, &entry) == JournalRead::Found)
        return entry;
    return std::nullopt;
}

bool isPlaceholderName(const QString &path)
{
    return path.endsWith(u".nextcloud"_s) || path.endsWith(u".owncloud"_s);
}

bool isHydrated(const QString &localFile)
{
    const QFileInfo info(localFile);
    if (!info.isFile())
        return false;
#if defined(Q_OS_WIN)
    // Cloud Files placeholders: reading the attributes does not hydrate them.
    const DWORD attributes = GetFileAttributesW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(localFile).utf16()));
    if (attributes == INVALID_FILE_ATTRIBUTES)
        return false;
    constexpr DWORD recallOnDataAccess = 0x00400000; // FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS
    constexpr DWORD recallOnOpen = 0x00040000;       // FILE_ATTRIBUTE_RECALL_ON_OPEN
    if (attributes & (recallOnDataAccess | recallOnOpen | FILE_ATTRIBUTE_OFFLINE))
        return false;
#elif defined(Q_OS_MACOS)
    // Dataless files of a File Provider domain.
    struct stat st {};
    if (::stat(QFile::encodeName(localFile).constData(), &st) == 0 && (st.st_flags & 0x40000000) != 0) // SF_DATALESS
        return false;
#endif
    return true;
}

// MARK: - Copies

// server-verify: the desktop client keeps its journal locked while it runs (SQLite EXCLUSIVE locking mode), so no
// other process can read it then. The server path then maps to the local path directly, and the file must have the
// index's size and modification time (the client gives what it downloads the server's time).
QString Copies::unjournaledCopy(const SyncFolder &folder, const MediaItem &item)
{
    const QString relative = folder.targetPath == u"/" ? item.path.mid(1) : item.path.mid(folder.targetPath.size());
    if (relative.isEmpty() || item.size <= 0 || item.modifiedAt <= 0)
        return {};
    const QString local = folder.localPath + relative;
    const QFileInfo info(local);
    if (!info.isFile() || info.size() != item.size ||
        std::abs(double(info.lastModified(QTimeZone::UTC).toMSecsSinceEpoch()) / 1000.0 - item.modifiedAt) > 1.0)
        return {};
    return isHydrated(local) ? local : QString();
}

Copies::Copies(QList<SyncFolder> folders)
    : m_folders(std::move(folders))
{
}

Copies Copies::forAccount(const QString &serverUrl, const QString &userId, const QString &configPath)
{
    return Copies(foldersFor(readConfig(configPath.isEmpty() ? defaultConfigPath() : configPath), serverUrl, userId));
}

QString Copies::localCopy(const MediaItem &item) const
{
    if (m_folders.isEmpty() || !item.path.startsWith(u'/') || item.etag.isEmpty())
        return {};
    for (const auto &folder : m_folders) {
        if (!item.path.startsWith(folder.targetPath) && folder.targetPath != u"/")
            continue;
        JournalEntry found;
        const auto read = readJournal(folder.journalPath, item.fileId, &found);
        if (read == JournalRead::Unreadable)
            return unjournaledCopy(folder, item);
        if (read == JournalRead::Missing)
            continue;
        const auto *entry = &found;
        // Only a real file with its data, of the version the index knows: a placeholder is never opened (that would
        // make the client download it behind the user's back).
        if (entry->type != 0 || isPlaceholderName(entry->path) || entry->etag != stripQuotes(item.etag))
            return {};
        const QString local = folder.localPath + entry->path;
        return isHydrated(local) ? local : QString();
    }
    return {};
}

} // namespace ncp::store::DesktopClient
