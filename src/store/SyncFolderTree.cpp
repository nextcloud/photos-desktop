// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosStore/Sync/SyncEngine+Targeted.swift.

#include "SyncFolderTree.h"

using namespace Qt::StringLiterals;

namespace ncp::store {

namespace Key {
static const QString folderTree = u"folderTree"_s;
static const QString folderSnapshot = u"folderSnapshot"_s;
static const QString targetedWalk = u"targetedWalk"_s;
static const QString targetedIncomplete = u"targetedIncomplete"_s;
static const QString lastFullReconcile = u"lastFullReconcile"_s;
// The engine's (SyncEngine.cpp).
static const QString reconcileWalk = u"reconcileWalk"_s;
static const QString suspectedMassDelete = u"suspectedMassDelete"_s;
static const QString lastReconcile = u"lastReconcile"_s;
} // namespace Key

void SyncFolderTree::createTables(Database &db)
{
    db.exec(QString::fromUtf16(uR"SQL(
CREATE TABLE IF NOT EXISTS syncFolder (path TEXT PRIMARY KEY, etag TEXT);
CREATE TABLE IF NOT EXISTS syncFolderSnapshot (path TEXT PRIMARY KEY, etag TEXT NOT NULL);
CREATE TABLE IF NOT EXISTS syncFolderQueue (path TEXT PRIMARY KEY, etag TEXT);
CREATE TABLE IF NOT EXISTS syncFolderMissing (fileId INTEGER PRIMARY KEY);
)SQL"));
}

SyncFolderTree::Walk SyncFolderTree::choose(int request, bool owed, const State &state, double now, double confirmationDelay)
{
    // "Sync now", and a refresh when nothing seems changed (the user suspects something): everything.
    if (request == 3 || (request == 2 && !owed))
        return Walk::Full;
    if (!state.treeMatches || state.fullWalkRunning)
        return Walk::Full;
    // The confirming listing of a suspected mass delete looks at every suspect, also in folders that did not change.
    if (state.suspectedMassDelete && now - *state.suspectedMassDelete >= confirmationDelay)
        return Walk::Full;
    return now - state.lastFullWalk < fullWalkInterval && now >= state.lastFullWalk ? Walk::Targeted : Walk::Full;
}

SyncFolderTree::State SyncFolderTree::state(const QString &walk)
{
    State result;
    result.treeMatches = !walk.isEmpty() && m_store.syncValue(Key::folderTree) == walk;
    result.fullWalkRunning = m_store.syncValue(Key::reconcileWalk).has_value();
    result.suspectedMassDelete = m_store.syncDouble(Key::suspectedMassDelete);
    // Before targeted walks every walk was a full one.
    result.lastFullWalk = m_store.syncDouble(Key::lastFullReconcile).value_or(m_store.syncDouble(Key::lastReconcile).value_or(0));
    return result;
}

void SyncFolderTree::storeSnapshot(const std::optional<std::vector<std::pair<QString, QString>>> &folders, const QString &walk)
{
    auto &db = m_store.db();
    db.transaction([&] {
        db.exec(u"DELETE FROM syncFolderSnapshot"_s);
        if (!folders) {
            m_store.setSyncValue(Key::folderSnapshot, std::nullopt);
            return;
        }
        auto insert = db.prepare(u"INSERT OR REPLACE INTO syncFolderSnapshot(path, etag) VALUES (?, ?)"_s);
        for (const auto &[path, etag] : *folders) {
            if (etag.isEmpty())
                continue; // listed again by the first targeted walk
            insert.reset();
            insert.bind(1, path);
            insert.bind(2, etag);
            insert.run();
        }
        m_store.setSyncValue(Key::folderSnapshot, walk);
    });
}

void SyncFolderTree::finishFullWalk(const QString &walk, double now)
{
    auto &db = m_store.db();
    db.transaction([&] {
        const bool snapshot = m_store.syncValue(Key::folderSnapshot) == walk;
        db.exec(u"DELETE FROM syncFolder"_s);
        if (snapshot)
            db.exec(u"INSERT INTO syncFolder(path, etag) SELECT path, etag FROM syncFolderSnapshot"_s);
        db.exec(u"DELETE FROM syncFolderSnapshot"_s);
        db.exec(u"DELETE FROM syncFolderQueue"_s);
        db.exec(u"DELETE FROM syncFolderMissing"_s);
        m_store.setSyncValue(Key::folderTree, snapshot ? std::optional(walk) : std::nullopt);
        m_store.setSyncValue(Key::folderSnapshot, std::nullopt);
        m_store.setSyncValue(Key::targetedWalk, std::nullopt);
        m_store.setSyncValue(Key::targetedIncomplete, std::nullopt);
        m_store.setSyncValue(Key::lastFullReconcile, QString::number(now, 'f', 3));
    });
}

void SyncFolderTree::beginTargeted(const QList<std::pair<QString, QString>> &roots, const QString &walk)
{
    if (m_store.syncValue(Key::targetedWalk) == walk)
        return; // under way: goes on from its queue
    auto &db = m_store.db();
    db.transaction([&] {
        db.exec(u"DELETE FROM syncFolderQueue"_s);
        db.exec(u"DELETE FROM syncFolderMissing"_s);
        for (const auto &[folder, etag] : roots) {
            const auto stored = db.scalar(u"SELECT etag FROM syncFolder WHERE path = ?"_s, {folder});
            const QString storedETag = stored && !stored->isNull() ? stored->toString() : QString();
            if (etag.isEmpty() || storedETag != etag)
                db.scalar(u"INSERT OR REPLACE INTO syncFolderQueue(path, etag) VALUES (?, ?)"_s,
                          {folder, etag.isEmpty() ? SqlValue() : SqlValue(etag)});
        }
        m_store.setSyncValue(Key::targetedWalk, walk);
        m_store.setSyncValue(Key::targetedIncomplete, std::nullopt);
    });
}

std::optional<QString> SyncFolderTree::nextQueued()
{
    const auto value = m_store.db().scalar(u"SELECT path FROM syncFolderQueue ORDER BY length(path), path LIMIT 1"_s);
    if (!value || value->isNull())
        return std::nullopt;
    return value->toString();
}

QList<FileId> SyncFolderTree::filesToRefresh(const net::SyncFolderListing &listing, const QSet<FileId> &pending,
                                             const QStringList &mimeTypes)
{
    QList<FileId> ids;
    QHash<FileId, const net::SyncFolderEntry *> files;
    for (const auto &entry : listing.children) {
        if (entry.isFolder || !entry.fileId || !mimeTypes.contains(entry.mimeType))
            continue;
        ids.append(*entry.fileId);
        files.insert(*entry.fileId, &entry);
    }
    QHash<FileId, std::pair<QString, QString>> stored;
    for (qsizetype start = 0; start < ids.size(); start += 500) {
        auto statement = m_store.db().prepare(u"SELECT fileId, etag, path FROM media WHERE fileId IN ("_s + idList(ids.mid(start, 500)) + u')');
        while (statement.step())
            stored.insert(statement.int64(0), {statement.text(1), statement.text(2)});
    }
    QList<FileId> result;
    for (const FileId id : ids) {
        if (pending.contains(id))
            continue;
        const auto row = stored.constFind(id);
        const auto *file = files.value(id);
        if (row == stored.cend() || row->first != file->etag || row->second != file->path)
            result.append(id);
    }
    return result;
}

std::pair<QString, QString> SyncFolderTree::range(const QString &folder)
{
    // `0` follows `/`.
    return folder == u"/" ? std::pair(u"/"_s, u"0"_s) : std::pair(folder + u'/', folder + u'0');
}

QString SyncFolderTree::child(const QString &folder, const QString &name)
{
    return folder == u"/" ? u'/' + name : folder + u'/' + name;
}

QString SyncFolderTree::parent(const QString &path)
{
    const auto slash = path.lastIndexOf(u'/');
    return slash <= 0 ? u"/"_s : path.left(slash);
}

QList<FileId> SyncFolderTree::rowsDirectlyIn(const QString &folder)
{
    const auto [lower, upper] = range(folder);
    // SQLite's substr() counts characters, QString::size() UTF-16 units: the offset is taken in SQL (`length(?)`), so a
    // folder name with characters outside the BMP (emoji, flags) does not shift it.
    auto statement = m_store.db().prepare(
        u"SELECT fileId FROM media WHERE path >= ? AND path < ? AND instr(substr(path, length(?) + 1), '/') = 0"_s);
    statement.bind(1, lower);
    statement.bind(2, upper);
    statement.bind(3, lower);
    QList<FileId> result;
    while (statement.step())
        result.append(statement.int64(0));
    return result;
}

QSet<QString> SyncFolderTree::subfolderNames(const QString &folder)
{
    const auto [lower, upper] = range(folder);
    QSet<QString> names;
    // The offset in characters, as in rowsDirectlyIn().
    auto rows = m_store.db().prepare(u"SELECT DISTINCT substr(rest, 1, instr(rest, '/') - 1) FROM ("
                                     u"SELECT substr(path, length(?) + 1) AS rest FROM media WHERE path >= ? AND path < ?) "
                                     u"WHERE instr(rest, '/') > 0"_s);
    rows.bind(1, lower);
    rows.bind(2, lower);
    rows.bind(3, upper);
    while (rows.step())
        names.insert(rows.text(0));
    auto folders = m_store.db().prepare(u"SELECT DISTINCT CASE WHEN instr(rest, '/') > 0 THEN substr(rest, 1, instr(rest, '/') - 1) "
                                        u"ELSE rest END FROM (SELECT substr(path, length(?) + 1) AS rest FROM syncFolder "
                                        u"WHERE path >= ? AND path < ?)"_s);
    folders.bind(1, lower);
    folders.bind(2, lower);
    folders.bind(3, upper);
    while (folders.step())
        names.insert(folders.text(0));
    names.remove(QString());
    return names;
}

void SyncFolderTree::noteMissingBelow(const QString &folder)
{
    const auto [lower, upper] = range(folder);
    m_store.db().scalar(u"INSERT OR IGNORE INTO syncFolderMissing(fileId) SELECT fileId FROM media WHERE path >= ? AND path < ?"_s,
                        {lower, upper});
}

void SyncFolderTree::forgetFoldersBelow(const QString &folder, bool includingItself)
{
    const auto [lower, upper] = range(folder);
    m_store.db().scalar(u"DELETE FROM syncFolder WHERE path >= ? AND path < ?"_s, {lower, upper});
    m_store.db().scalar(u"DELETE FROM syncFolderQueue WHERE path >= ? AND path < ?"_s, {lower, upper});
    if (includingItself)
        m_store.db().scalar(u"DELETE FROM syncFolder WHERE path = ?"_s, {folder});
}

void SyncFolderTree::invalidate(const QString &folder)
{
    QString path = folder;
    while (true) {
        m_store.db().scalar(u"UPDATE syncFolder SET etag = NULL WHERE path = ?"_s, {path});
        if (path == u"/" || path.isEmpty())
            break;
        const QString up = parent(path);
        if (up == path)
            break;
        path = up;
    }
}

void SyncFolderTree::recordListing(const QString &path, const net::SyncFolderListing &listing)
{
    auto &db = m_store.db();
    db.transaction([&] {
        // What this listing shows exists, wherever an earlier listing of this walk missed it.
        QList<FileId> listed;
        QSet<QString> names;
        for (const auto &entry : listing.children) {
            if (entry.isFolder)
                names.insert(entry.path.section(u'/', -1));
            else if (entry.fileId)
                listed.append(*entry.fileId);
        }
        for (qsizetype start = 0; start < listed.size(); start += 500)
            db.exec(u"DELETE FROM syncFolderMissing WHERE fileId IN ("_s + idList(listed.mid(start, 500)) + u')');
        // Rows of files directly in this folder that it does not list any more.
        const QSet<FileId> listedSet(listed.begin(), listed.end());
        auto insert = db.prepare(u"INSERT OR IGNORE INTO syncFolderMissing(fileId) VALUES (?)"_s);
        for (const FileId id : rowsDirectlyIn(path)) {
            if (listedSet.contains(id))
                continue;
            insert.reset();
            insert.bind(1, id);
            insert.run();
        }
        // Rows below subfolders that are not there any more (deleted, moved or renamed away).
        for (const QString &name : subfolderNames(path)) {
            if (names.contains(name))
                continue;
            const QString gone = child(path, name);
            noteMissingBelow(gone);
            forgetFoldersBelow(gone, true);
        }
        // Subfolders that are new or changed are listed next; unchanged ones (and everything below them) are not.
        for (const auto &entry : listing.children) {
            if (!entry.isFolder)
                continue;
            const auto stored = db.scalar(u"SELECT etag FROM syncFolder WHERE path = ?"_s, {entry.path});
            const QString storedETag = stored && !stored->isNull() ? stored->toString() : QString();
            if (entry.etag.isEmpty() || storedETag != entry.etag)
                db.scalar(u"INSERT OR REPLACE INTO syncFolderQueue(path, etag) VALUES (?, ?)"_s, {entry.path, entry.etag});
        }
        // The ETag this listing was made at: a change after it shows up as another ETag at the next walk.
        db.scalar(u"INSERT OR REPLACE INTO syncFolder(path, etag) VALUES (?, ?)"_s,
                  {path, listing.etag.isEmpty() ? SqlValue() : SqlValue(listing.etag)});
        db.scalar(u"DELETE FROM syncFolderQueue WHERE path = ?"_s, {path});
    });
}

void SyncFolderTree::folderGone(const QString &path)
{
    m_store.db().transaction([&] {
        noteMissingBelow(path);
        forgetFoldersBelow(path, true);
        m_store.db().scalar(u"DELETE FROM syncFolderQueue WHERE path = ?"_s, {path});
    });
}

void SyncFolderTree::folderUnavailable(const QString &path)
{
    m_store.db().transaction([&] {
        invalidate(path);
        m_store.db().scalar(u"DELETE FROM syncFolderQueue WHERE path = ?"_s, {path});
        m_store.setSyncValue(Key::targetedIncomplete, u"1"_s);
    });
}

QList<FileId> SyncFolderTree::missing()
{
    QList<FileId> result;
    auto statement = m_store.db().prepare(u"SELECT fileId FROM syncFolderMissing WHERE fileId IN (SELECT fileId FROM media)"_s);
    while (statement.step())
        result.append(statement.int64(0));
    return result;
}

bool SyncFolderTree::finishTargeted(double now)
{
    const bool incomplete = m_store.syncValue(Key::targetedIncomplete) == u"1";
    m_store.db().transaction([&] {
        m_store.db().exec(u"DELETE FROM syncFolderMissing"_s);
        m_store.setSyncValue(Key::targetedWalk, std::nullopt);
        m_store.setSyncValue(Key::targetedIncomplete, std::nullopt);
        m_store.setSyncValue(Key::lastReconcile, QString::number(now, 'f', 3));
    });
    return incomplete;
}

} // namespace ncp::store
