// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The queries of Discover (SPEC §7.7, §7.12): search with filter chips over the local index (AND between kinds, OR within
// a kind, Apple SR-2), the names search suggestions and the command palette know, the rows the memory engine reads, and
// smart albums kept on this device (Apple SR-5, "On this device").
// Behaviour as photos-apple (Apple SR-2, SR-3, SR-5).

#pragma once

#include "AccountStore.h"
#include "domain/Memories.h"
#include "domain/NaturalSearch.h"
#include "domain/SearchFilter.h"

namespace ncp::store::Discover {

/// The grid items that match all chips (timeline items, not archived). `json` is a JSON array of `SearchFilter`s, or a
/// smart album rule (organize: `domain::SmartRule` JSON).
std::vector<GridItem> searchItems(Database &db, const QList<domain::SearchFilter> &filters);
std::vector<GridItem> searchItems(Database &db, const QString &json);
/// The tables a chip search depends on.
QSet<QString> searchTables();

/// Places, people, tags and album titles of the library, most used first.
domain::SearchVocabulary vocabulary(Database &db);

/// The rows the memory engine reads: every visible timeline item.
std::vector<domain::MemoryItem> memoryItems(Database &db);

/// The years of the library with their photo counts, newest first (local time).
QList<std::pair<int, int>> years(Database &db);

struct SmartAlbum
{
    QString id;
    QString name;
    QList<domain::SearchFilter> filters;
    double createdAt = 0;
    /// organize: the builder's rule (`domain::SmartRule` JSON), when the album has one; it wins over `filters`.
    QString rules;
};
std::vector<SmartAlbum> smartAlbums(Database &db);
std::optional<SmartAlbum> smartAlbum(Database &db, const QString &id);
/// Saves a new smart album; returns its id.
QString addSmartAlbum(Database &db, const QString &name, const QList<domain::SearchFilter> &filters);
void renameSmartAlbum(Database &db, const QString &id, const QString &name);
void removeSmartAlbum(Database &db, const QString &id);

/// The migration step that adds the `smartAlbum` table (schema version 2).
void createSmartAlbumTable(Database &db);

} // namespace ncp::store::Discover
