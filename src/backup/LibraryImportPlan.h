// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// What the chosen exports hold, ready to import (SPEC-2026-11-27 §7.1 row §15.7, Apple §15.7 "Sources", "Nothing
// twice"): one adapter per service, each taking the files the ones before it left (Apple's CSV files claim their
// folders, Google's sidecars and folders next, any other photo is imported as a plain file). Copies of a photo in album
// folders are imported once; the same photo in two exports is imported once, keeping the copy with the more exact time
// and merging albums, caption and favourite. Pure apart from reading the small index files; for a worker thread. Ported
// from photos-apple: PhotosBackup/Import/ImportPlan.swift (Instagram, Facebook and the Mac's Photos library are not
// part of the desktop app).

#pragma once

#include "LibraryImportFiles.h"

#include <QHash>
#include <QSet>

#include <optional>

namespace ncp::backup {

/// Where photos come from.
enum class LibraryImportSource { GooglePhotos, ICloudPhotos, Files };
/// The folder below the destination that the source's photos go to. Not translated: it is a server folder.
QString folderName(LibraryImportSource source);
/// `googlePhotos`, `iCloudPhotos`, `files`.
QString toString(LibraryImportSource source);

/// What an export says about a photo beyond the file itself.
struct LibraryImportMetadata
{
    /// How exact `takenAt` is: to the second (a Takeout sidecar) or to the minute (Apple's export drops seconds).
    enum class TimeSource { Capture, CaptureMinute };

    std::optional<double> takenAt;
    TimeSource timeSource = TimeSource::Capture;
    std::optional<double> latitude;
    std::optional<double> longitude;
    std::optional<double> altitude;
    QString caption;
    bool favorite = false;
    /// Hidden or archived in the service: goes to the archive.
    bool hidden = false;

    bool hasLocation() const { return latitude && longitude; }
    bool isEmpty() const { return !takenAt && !hasLocation() && caption.isEmpty() && !favorite && !hidden; }
    /// Adds what `other` knows and this does not; seconds win over minutes.
    void merge(const LibraryImportMetadata &other);
    bool operator==(const LibraryImportMetadata &) const = default;
};

/// One photo or video to import.
struct LibraryImportItem
{
    /// Stable across runs of the same export (source, path or name, size, capture time), for resuming.
    QString id;
    /// Index into `LibraryImportFiles::files()`.
    int file = -1;
    QString name;
    quint64 size = 0;
    MediaKind kind = MediaKind::Image;
    LibraryImportSource source = LibraryImportSource::Files;
    LibraryImportMetadata metadata;
    /// Titles of the albums it is in.
    QStringList albums;
    /// Other sources that had the same photo (bit per source).
    int alsoIn = 0;

    static QString key(LibraryImportSource source, const QString &name, quint64 size, std::optional<double> takenAt);
};

/// Why something in an export is not imported. The summary lists each reason with its count and examples.
enum class LibraryImportSkip {
    /// In the service's trash ("Recently Deleted", "Trash", `trashed`, `deleted=yes`).
    Deleted,
    /// A file the Photos app cannot show (other than the export's own index files).
    UnsupportedType,
    /// Apple's export lists photos without their files (Advanced Data Protection is on).
    ListedWithoutFile,
    /// A ZIP part could not be read.
    UnreadableArchive,
};
QString toString(LibraryImportSkip reason);
inline constexpr int libraryImportSkipCount = 4;

struct LibraryImportAlbum
{
    QString title;
    LibraryImportSource source = LibraryImportSource::Files;
    bool operator==(const LibraryImportAlbum &) const = default;
};

struct LibraryImportPlan
{
    std::vector<LibraryImportItem> items;
    /// Album titles in the order they first appear.
    QList<LibraryImportAlbum> albums;
    QHash<int, int> skipped; // LibraryImportSkip → count
    QHash<int, QStringList> skippedExamples;
    /// Copies of the same file within one export (a year folder and album folders), imported once.
    int duplicatesInExport = 0;
    /// The same photo in two of the chosen exports, imported once.
    int duplicatesAcrossSources = 0;
    /// Photos the export has no details for (they keep the date in their own metadata).
    int withoutDetails = 0;
    /// Identifies the plan for the resume journal.
    QString key;

    quint64 totalBytes() const;
    int photoCount() const;
    int videoCount() const;
    int skippedTotal() const;
    /// The sources in the plan with their counts, the biggest first.
    QList<std::pair<LibraryImportSource, int>> sources() const;
    /// The first and last capture year (local time).
    std::optional<std::pair<int, int>> years() const;
    void computeKey();
};

/// What one adapter found in the files it recognised.
struct LibraryImportFindings
{
    std::vector<LibraryImportItem> items;
    QList<LibraryImportAlbum> albums;
    QHash<int, int> skipped;
    QHash<int, QStringList> skippedExamples;
    int duplicates = 0;
    int withoutDetails = 0;
    /// Files the adapter read or imports; the next adapters leave them alone.
    QSet<int> claimed;

    void skip(LibraryImportSkip reason, const QString &name, int count = 1);
    void addAlbum(const QString &title, LibraryImportSource source);
    /// Adds an item unless the same file (id) was added already; then only its albums and details go to the first
    /// one. Returns whether the item is new.
    bool add(const LibraryImportItem &item, QHash<QString, int> &index);
};

namespace LibraryImportPlanner {

/// Builds the plan for what the user picked. `problems` (unreadable ZIPs from opening) are counted as skipped.
LibraryImportPlan plan(const LibraryImportFiles &files, const QStringList &problems = {}, const std::atomic<bool> *cancel = nullptr);

/// The same photo in two exports: the same name and size, or the same kind, size and capture second (Apple's
/// minute times: the same minute). The copy with the better time is kept and gets the albums, captions and
/// favourites of the others. Returns how many were merged.
int mergeAcrossSources(std::vector<LibraryImportItem> &items);

/// Every photo or video no other adapter claimed: imported as it is, the date from its own metadata.
LibraryImportFindings plainFiles(const LibraryImportFiles &files, const QList<int> &unclaimed);

} // namespace LibraryImportPlanner

} // namespace ncp::backup
