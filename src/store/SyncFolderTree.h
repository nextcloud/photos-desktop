// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// memory-perf: the targeted sync walk (Apple §22.4.2, STATUS D1). A reconciliation a change owes walks only the folders
// whose recursive ETag changed, instead of paging through the whole library:
// - Folder tree: `syncFolder` (path → recursive ETag as the index last agreed with it). When a full walk begins, every
//   folder below the roots is read with its ETag into `syncFolderSnapshot`; when that walk is through, the snapshot
//   becomes the tree. A change made during the walk shows up as another ETag later instead of being missed.
// - Targeted walk: the roots whose ETag differs from the tree are queued (`syncFolderQueue`); each queued folder is listed
//   (Depth 1) and, in one transaction, its changed files are read again by id (by the engine), rows of files it no longer
//   lists and rows below subfolders that are gone are noted as missing (`syncFolderMissing`), a file listed anywhere in
//   the walk is struck from that list (a move lists it in its new folder), new or changed subfolders are queued, and its
//   own ETag is stored. When the queue is empty the missing rows go through the mass-delete guard.
// - Resumable: the queue and the missing list are tables. A folder that cannot be listed (503) counts nothing below it as
//   missing; it and every folder above it lose their stored ETag and the walk owes another one. A 404 counts everything
//   below it as missing.
// - Which walk: targeted for the walks a change owes; full for "Sync now", a refresh without a changed ETag, the
//   confirming walk of a suspected mass delete, no tree for these roots, and at least once a day.
// Ported from photos-apple: PhotosStore/Sync/SyncEngine+Targeted.swift.

#pragma once

#include "AccountStore.h"
#include "net/SyncListing.h"

#include <QSet>

#include <optional>

namespace ncp::store {

class SyncFolderTree
{
public:
    explicit SyncFolderTree(AccountStore &store)
        : m_store(store)
    {
    }

    /// Migration 11 (memory-perf).
    static void createTables(Database &db);

    enum class Walk { Full, Targeted };
    /// The longest time without a full walk (what changes no ETag: a place filled in later, storages that do not tell
    /// their parents).
    static constexpr double fullWalkInterval = 24 * 3600;
    /// What decides the walk (sync values, read by `state`).
    struct State
    {
        /// A folder tree is stored for these roots.
        bool treeMatches = false;
        /// A full walk is under way (resumed next time).
        bool fullWalkRunning = false;
        std::optional<double> suspectedMassDelete;
        double lastFullWalk = 0;
    };
    /// `request` is SyncEngine::Reconcile (0 if due, 1 opened, 2 refresh, 3 now).
    static Walk choose(int request, bool owed, const State &state, double now, double confirmationDelay);
    State state(const QString &walk);

    // Full walk
    /// The folders read when a full walk begins (`nullopt`: the server did not answer; walks stay full ones).
    void storeSnapshot(const std::optional<std::vector<std::pair<QString, QString>>> &folders, const QString &walk);
    /// A full walk is through: its snapshot becomes the tree; a targeted walk under way is void.
    void finishFullWalk(const QString &walk, double now);

    // Targeted walk
    /// Queues the roots whose ETag differs from the tree (unless this walk is under way already: it goes on).
    void beginTargeted(const QList<std::pair<QString, QString>> &roots, const QString &walk);
    std::optional<QString> nextQueued();
    /// The listed files that are new or differ from their row (ETag, path), except `pending` ones.
    QList<FileId> filesToRefresh(const net::SyncFolderListing &listing, const QSet<FileId> &pending, const QStringList &mimeTypes);
    /// Records a listing (one transaction): missing rows, queued subfolders, the folder's ETag.
    void recordListing(const QString &path, const net::SyncFolderListing &listing);
    /// The folder is gone (404): everything below it is missing unless another listing meets it.
    void folderGone(const QString &path);
    /// The folder could not be listed (503…): nothing below it is missing; it and its parents are listed again next time.
    void folderUnavailable(const QString &path);
    /// The rows the walk found missing (still in the index).
    QList<FileId> missing();
    /// The walk is through; returns whether a listing failed (another walk is owed).
    bool finishTargeted(double now);

    /// The bounds of a path range scan below `folder` (`folder/` up to `folder0`).
    static std::pair<QString, QString> range(const QString &folder);
    static QString child(const QString &folder, const QString &name);
    static QString parent(const QString &path);

private:
    QList<FileId> rowsDirectlyIn(const QString &folder);
    QSet<QString> subfolderNames(const QString &folder);
    void noteMissingBelow(const QString &folder);
    void forgetFoldersBelow(const QString &folder, bool includingItself);
    void invalidate(const QString &folder);

    AccountStore &m_store;
};

} // namespace ncp::store
