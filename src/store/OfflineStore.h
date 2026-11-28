// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Offline albums, places and selections in the account database (SPEC §7.19, Apple §7.19): what is pinned
// (`offlinePin`, `offlinePinItem`), which files that wants, and the files kept (`offlineFile`, names relative to the
// account's Offline folder). Queries only; the downloads are `core::OfflineFiles`.
// Ported in spirit from photos-apple: PhotosCore/OfflineManager.swift.

#pragma once

#include "AccountStore.h"

namespace ncp::store::Offline {

/// Pin ids: `album:<album id>`, `place:<name>`, `selection:<uuid>`.
QString albumPinId(const QString &albumId);
QString placePinId(const QString &place);

struct Pin
{
    QString id;
    QString title;
    double createdAt = 0;
    /// Files the pin wants, and how many of them are kept already (with their size).
    int wanted = 0;
    int kept = 0;
    qint64 bytes = 0;
    QString kind() const { return id.section(u':', 0, 0); }
    QString key() const { return id.section(u':', 1); }
};

struct File
{
    FileId fileId = 0;
    QString etag;
    /// File name inside the Offline folder.
    QString localPath;
    qint64 bytes = 0;
    double downloadedAt = 0;
};

struct Totals
{
    int files = 0;
    qint64 bytes = 0;
};

void pin(AccountStore &store, const QString &id, const QString &title, const QList<FileId> &items = {});
void unpin(AccountStore &store, const QString &id);
bool isPinned(AccountStore &store, const QString &id);
QStringList pinIds(AccountStore &store);
std::vector<Pin> pins(AccountStore &store);
/// Whether the content of every pinned album is known locally (read from the server once); only then may files be
/// removed because no pin wants them.
bool allPinnedContentKnown(AccountStore &store);

/// The files every pin together wants.
QSet<FileId> wantedFiles(AccountStore &store);

std::optional<File> file(AccountStore &store, FileId fileId);
std::vector<File> files(AccountStore &store);
QSet<FileId> fileIds(AccountStore &store);
void putFile(AccountStore &store, const File &file);
void removeFiles(AccountStore &store, const QList<FileId> &fileIds);
Totals totals(AccountStore &store);
/// Forgets every pin and file (the caller deletes the folder).
void removeAll(AccountStore &store);

} // namespace ncp::store::Offline
