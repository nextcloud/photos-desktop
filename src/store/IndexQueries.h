// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Narrow queries over the local index that the view models and the services in `core` ask for (SPEC §4.2.2: all UI
// reads come from the store), and the one optimistic write of Rename… (SPEC §4.2.4). They were SQL statements inside
// `src/ui` before; nothing here changes the schema.

#pragma once

#include "AccountStore.h"
#include "domain/GlobeGeo.h"

#include <QHash>
#include <QRectF>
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

// MARK: Clean up (SPEC §7.21, Apple §19.3)

/// Visible items that share size, capture second and pixel size with another one (Apple's duplicates query).
QList<FileId> duplicateCandidateIds(Database &db);
/// Visible videos, PNGs and images whose name matches one of the LIKE patterns of screenshots.
QList<FileId> freeUpCandidateIds(Database &db, const QStringList &screenshotLikePatterns);

// MARK: Travel and "Then and now" (Apple §15.6)

/// The geotagged visible photos (a few columns each).
std::vector<domain::LocatedItem> locatedItems(Database &db);
/// Those in the box around `center` (a little larger than `radius` metres), as in TravelQueries.swift.
std::vector<domain::LocatedItem> locatedItemsNear(Database &db, const domain::GeoCoordinate &center, double radius);

// MARK: Lookups by file id

/// The ETags of these files (for preview URLs).
QHash<FileId, QString> etags(Database &db, const QList<FileId> &ids);
/// The blurhashes of these files; children of other people's albums are looked up in `collectionMedia`.
QHash<FileId, QString> blurhashes(Database &db, const QList<FileId> &ids);
/// The file ids of an album as the index has them.
QList<FileId> albumFileIds(Database &db, const QString &albumId);
/// Own, visible files taken (else modified) between two times (GPX geotagging).
QList<FileId> ownVisibleIdsBetween(Database &db, double from, double to);
/// Recognize's face box of `person` per photo (fractions of the picture); the larger one when a person is found
/// twice in a photo.
QHash<FileId, QRectF> personFaceBoxes(Database &db, const QString &person);

// MARK: Outbox

/// Whether a change of this album's collaborators is still waiting in the outbox.
bool hasPendingCollaborators(Database &db, const QString &albumId);

} // namespace ncp::store::IndexQueries
