// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The queries of the organising tools (SPEC-2026-11-27 §7.1 rows §15.7 and §16.4): smart album rules evaluated over the
// local index (one SQL condition per rule, so the builder counts while the user edits), folder rules with what they
// handled and their log, and the journal that makes a library import resumable. Migration 7 adds their tables.
// Behaviour as photos-apple: PhotosStore/Queries/OrganizeStore.swift (rule context), PhotosBackup/Import (journal).

#pragma once

#include "AccountStore.h"
#include "domain/FolderRule.h"
#include "domain/SmartRule.h"

#include <QHash>
#include <QSet>

namespace ncp::store::Organize {

/// Migration 7: `smartAlbum.rules`, `folderRule`, `folderRuleHandled`, `folderRuleLog`, `libraryImport`,
/// `libraryImportItem`.
void createTables(Database &db);

// MARK: Smart album rules

/// The SQL condition of a rule over `media m` (timeline items only); `now` for the "last n days" conditions.
QString ruleCondition(const domain::SmartRule &rule, QList<SqlValue> &args, double now);
/// The grid items that match, in the rule's order and limit.
std::vector<GridItem> ruleItems(Database &db, const domain::SmartRule &rule);
/// How many photos match (without the limit), and the first `firstCount` file ids in the rule's order.
int ruleCount(Database &db, const domain::SmartRule &rule, QList<FileId> *first = nullptr, int firstCount = 0);
/// The tables a rule depends on.
QSet<QString> ruleTables();
/// Whether some camera details are cached (`exifCache`): without them the builder leaves camera conditions out.
bool hasCameraDetails(Database &db);
/// create-finish: the cameras (or lenses) of the library, most used first, for the builder's suggestions.
QStringList cameraNames(Database &db, bool lenses);

/// A smart album's rule: its saved rule, else the rule of its saved search chips. Nothing when there is no such album.
std::optional<std::pair<QString, domain::SmartRule>> smartAlbumRule(Database &db, const QString &id);
/// Saves a new smart album with a rule; returns its id.
QString addRuleSmartAlbum(Database &db, const QString &name, const domain::SmartRule &rule);
/// Replaces the name and rule of a smart album (a saved search becomes a rule album).
void updateSmartAlbumRule(Database &db, const QString &id, const QString &name, const domain::SmartRule &rule);

// MARK: Folder rules

std::vector<domain::FolderRule> folderRules(Database &db);
void saveFolderRule(Database &db, const domain::FolderRule &rule);
void removeFolderRule(Database &db, const QString &id);
QHash<QString, QSet<FileId>> handledFiles(Database &db);
void markHandled(Database &db, const QString &ruleId, const QList<FileId> &fileIds);

struct FolderRuleLogEntry
{
    qint64 id = 0;
    QString ruleId;
    QString ruleName;
    double ranAt = 0;
    int count = 0;
    QString device;
    QString error;
};
/// Notes a run (the newest 200 entries are kept).
void addLog(Database &db, const FolderRuleLogEntry &entry);
std::vector<FolderRuleLogEntry> log(Database &db, int limit = 200);
inline constexpr int maxLogEntries = 200;

/// The index rows folder rules look at: own timeline files in the rules' folders.
QList<domain::FolderRulePlanner::Photo> folderRulePhotos(Database &db, const QStringList &folders);
/// The file ids of each own album, by lower-case title.
QHash<QString, QSet<FileId>> albumMembers(Database &db);

// MARK: Library import journal

struct ImportRun
{
    QString key;
    /// What the user picked (local paths).
    QStringList sources;
    QString destination;
    double createdAt = 0;
    double finishedAt = 0;
    /// The summary of a finished run (JSON).
    QString summary;
};
void saveImportRun(Database &db, const ImportRun &run);
std::optional<ImportRun> importRun(Database &db, const QString &key);
/// The newest run that has not finished, for "Resume Import".
std::optional<ImportRun> unfinishedImportRun(Database &db);
void finishImportRun(Database &db, const QString &key, const QString &summary);
void removeImportRun(Database &db, const QString &key);

struct ImportItemState
{
    /// `uploaded`, `matched`, `failed`.
    QString state;
    QString serverPath;
    FileId fileId = 0;
    QString detail;
};
QHash<QString, ImportItemState> importItems(Database &db, const QString &key);
void setImportItem(Database &db, const QString &key, const QString &itemId, const ImportItemState &state);

} // namespace ncp::store::Organize
