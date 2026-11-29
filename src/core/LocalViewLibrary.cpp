// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "LocalViewLibrary.h"

#include "store/Sqlite.h"

#include <QDir>
#include <QFileInfo>
#include <QLoggingCategory>

Q_LOGGING_CATEGORY(lcLocalViewLibrary, "ncp.localview.library")

using namespace Qt::StringLiterals;

namespace ncp::core::LocalViewLibrary {

namespace {

constexpr Qt::CaseSensitivity pathCase =
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    Qt::CaseInsensitive;
#else
    Qt::CaseSensitive;
#endif

/// The sync folder that holds the file and the file's path relative to it.
std::optional<std::pair<store::DesktopClient::SyncFolder, QString>>
folderOf(const QString &localPath, const QList<store::DesktopClient::SyncFolder> &folders)
{
    const QString path = QDir::fromNativeSeparators(QFileInfo(localPath).absoluteFilePath());
    for (const auto &folder : folders) {
        QString root = QDir::fromNativeSeparators(folder.localPath);
        if (!root.endsWith(u'/'))
            root += u'/';
        if (path.startsWith(root, pathCase) && path.size() > root.size())
            return std::pair{folder, path.mid(root.size())};
    }
    return std::nullopt;
}

bool usable(store::Database &db, FileId fileId)
{
    return db.scalar(u"SELECT 1 FROM media WHERE fileId = ? AND isArchived = 0 AND isLivePhotoVideo = 0"_s, {qint64(fileId)})
        .has_value();
}

std::optional<FileId> first(store::Database &db, const QString &sql, const QList<store::SqlValue> &args)
{
    if (const auto value = db.scalar(sql, args))
        return FileId(value->toLongLong());
    return std::nullopt;
}

} // namespace

QString serverPathFor(const QString &localPath, const QList<store::DesktopClient::SyncFolder> &folders)
{
    const auto found = folderOf(localPath, folders);
    if (!found)
        return {};
    QString target = found->first.targetPath;
    if (!target.startsWith(u'/'))
        target.prepend(u'/');
    if (!target.endsWith(u'/'))
        target += u'/';
    return target + found->second;
}

std::optional<FileId> journalFileId(const QString &localPath, const QList<store::DesktopClient::SyncFolder> &folders)
{
    const auto found = folderOf(localPath, folders);
    if (!found || found->first.journalPath.isEmpty() || !QFileInfo(found->first.journalPath).isFile())
        return std::nullopt;
    try {
        store::Database journal(found->first.journalPath, store::Database::Mode::ReadOnly);
        auto statement = journal.prepare(u"SELECT fileid FROM metadata WHERE path = ?"_s);
        statement.bind(1, found->second);
        if (statement.step()) {
            const FileId id = store::DesktopClient::numericFileId(statement.text(0));
            if (id > 0)
                return id;
        }
    } catch (const store::SqlError &error) {
        qCDebug(lcLocalViewLibrary) << "journal not readable:" << error.message();
    }
    return std::nullopt;
}

Result find(const QString &databasePath, const Query &query, std::optional<FileId> journalId)
{
    if (databasePath.isEmpty() || !QFileInfo(databasePath).isFile())
        return {};
    try {
        store::Database db(databasePath, store::Database::Mode::ReadOnly);
        if (journalId && usable(db, *journalId))
            return {*journalId, Match::Journal};
        const QString visible = u" AND isArchived = 0 AND isLivePhotoVideo = 0"_s;
        if (!query.serverPath.isEmpty()) {
            if (const auto id = first(db, u"SELECT fileId FROM media WHERE path = ?"_s + visible, {query.serverPath}))
                return {*id, Match::Path};
        }
        if (query.size >= 0 && !query.name.isEmpty()) {
            if (const auto id = first(db, u"SELECT fileId FROM media WHERE name = ? COLLATE NOCASE AND size = ?"_s + visible +
                                              u" ORDER BY fileId LIMIT 1"_s,
                                      {query.name, query.size}))
                return {*id, Match::NameAndSize};
        }
        if (query.size > 0 && query.capturedAt) {
            // Within a second (EXIF has whole seconds; the server may round differently).
            if (const auto id = first(db, u"SELECT fileId FROM media WHERE size = ? AND capturedAt BETWEEN ? AND ?"_s + visible +
                                              u" ORDER BY abs(capturedAt - ?) LIMIT 1"_s,
                                      {query.size, *query.capturedAt - 1.0, *query.capturedAt + 1.0, *query.capturedAt}))
                return {*id, Match::SizeAndTime};
        }
    } catch (const store::SqlError &error) {
        qCWarning(lcLocalViewLibrary) << "index not readable:" << error.message();
    }
    return {};
}

QString matchName(Match match)
{
    switch (match) {
    case Match::Journal:
        return u"journal"_s;
    case Match::Path:
        return u"path"_s;
    case Match::NameAndSize:
        return u"name-size"_s;
    case Match::SizeAndTime:
        return u"size-time"_s;
    case Match::None:
        break;
    }
    return {};
}

} // namespace ncp::core::LocalViewLibrary
