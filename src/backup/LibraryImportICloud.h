// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Apple's data export of iCloud Photos (SPEC-2026-11-27 §7.1 row §15.7, Apple §15.7; privacy.apple.com, "Request a copy
// of your data"): parts named `iCloud Photos Part 1 of 72` (translated: `iCloud Fotos Teil 1 von 37`), each with
// `Photos/` and its own `Photo Details.csv` (`-1`, `-2`… when long), `Recently Deleted/`, and in one part `Albums/`
// with one CSV per album listing file names. Shared albums come as folders (`iCloud Shared Albums/My Albums/<album>`).
// `Photo Details.csv`: `imgName,fileChecksum,favorite,hidden,deleted,originalCreationDate,…`, flags `yes`/`no`, dates
// `Tuesday November 19,2024 8:31 AM GMT` (UTC, to the minute). Rows belong to the files of their own folder: the
// camera's counter repeats, so a name alone does not identify a photo across parts.
// Ported from photos-apple: PhotosBackup/Import/Sources/AppleICloudExport.swift (nested ZIPs inside parts are not
// unpacked here).

#pragma once

#include "LibraryImportPlan.h"

namespace ncp::backup::LibraryImportICloud {

/// A small CSV reader (RFC 4180: quoted fields with commas, doubled quotes and line breaks; a BOM is skipped).
QList<QStringList> parseCsv(const QString &text);
/// `Tuesday November 19,2024 8:31 AM GMT`, with or without the weekday and the space after the comma. NaN when not.
double parseDate(const QString &text);
/// A part's top folder: "iCloud Photos Part 1 of 72", "iCloud Fotos Teil 1 von 37".
bool isPartFolder(const QString &name);
bool isSharedAlbumsFolder(const QString &name);

LibraryImportFindings read(const LibraryImportFiles &files, const QList<int> &unclaimed, const std::atomic<bool> *cancel = nullptr);

} // namespace ncp::backup::LibraryImportICloud
