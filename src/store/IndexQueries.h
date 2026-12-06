// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Narrow queries over the local index that the view models and the services in `core` ask for (SPEC §4.2.2: all UI
// reads come from the store), and the one optimistic write of Rename… (SPEC §4.2.4). They were SQL statements inside
// `src/ui` before; nothing here changes the schema.

#pragma once

#include "AccountStore.h"

#include <QHash>
#include <QSet>
#include <QStringList>

namespace ncp::store::IndexQueries {

// MARK: Batch fixes (Apple §16.4.2)

/// The names of the files directly in each folder (`/Photos/2024`, `/` for the top folder).
QHash<QString, QSet<QString>> namesInFolders(Database &db, const QSet<QString> &folders);
/// Queues the MOVE of `item` to `destination` (a full path) in the outbox and shows the new name at once (the move
/// updates the path; the next sync confirms both).
void queueRename(AccountStore &store, const MediaItem &item, const QString &destination);
/// The newest located photos of the library (not archived, no Live Photo videos, not at 0/0).
QList<FileId> recentLocatedIds(Database &db, int limit);

// MARK: Folder rules (Apple §16.4.4)

/// The folders of the user's own files that the index knows, sorted.
QStringList knownFolders(Database &db, int limit);
/// The id of the own album with this title (case-insensitive).
std::optional<QString> ownAlbumId(Database &db, const QString &title);

} // namespace ncp::store::IndexQueries
