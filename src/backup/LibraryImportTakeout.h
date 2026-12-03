// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Google Takeout (SPEC-2026-11-27 §7.1 row §15.7, Apple §7.18.10 and §15.7): year folders (`Photos from 2019`), album
// folders with a `metadata.json` (its name translated), JSON sidecars next to the media, the trash folder. Sidecars are
// matched with the server's rules (`TakeoutSidecarService`): truncated names, `(1)` copy suffixes after the extension,
// `.supplemental-metadata` (also cut short), edited copies and Live Photo videos sharing the picture's sidecar.
// `favorited` → favourite, `archived` → archive, `trashed` → left out.
// Ported from photos-apple: PhotosBackup/Import/Sources/GoogleTakeoutSidecars.swift, GoogleTakeoutExport.swift.

#pragma once

#include "LibraryImportPlan.h"

namespace ncp::backup::LibraryImportTakeout {

/// Sidecar names of one folder, by copy suffix (`""`, `"(1)"` …) and by the name of the file they describe (as far as
/// it survived truncation).
using Index = QHash<QString, QHash<QString, QString>>;

bool isSidecarName(const QString &name);
Index index(const QStringList &names);
/// The name of the sidecar of a media file in the same folder, when there is one.
std::optional<QString> sidecar(const QString &mediaName, const Index &sidecars);
/// The names whose sidecar may describe a media file, most specific first, with their copy suffix.
QList<std::pair<QString, QString>> describedNames(const QString &mediaName);
/// Suffixes Google Photos appends to edited copies, per language.
const QStringList &editedSuffixes();

struct Sidecar
{
    LibraryImportMetadata metadata;
    bool trashed = false;
};
/// Reads a sidecar; nothing when it is not JSON.
std::optional<Sidecar> read(const QByteArray &data);
/// The title of an album folder from its `metadata.json` (also the older `albumData` wrapper); nothing for others.
std::optional<QString> albumTitle(const QByteArray &data);

bool isYearFolder(const QString &name);

/// The adapter: reads the files not claimed before.
LibraryImportFindings read(const LibraryImportFiles &files, const QList<int> &unclaimed, const std::atomic<bool> *cancel = nullptr);

} // namespace ncp::backup::LibraryImportTakeout
