// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Local files of the backup sources (SPEC §7.17.1): which files count (timeline types + RAW, sidecars), what is
// excluded (hidden and temporary files, the app's own data, desktop-client sync folders), online-only placeholders,
// suggested folders per platform, SHA-256 and the walk of a source.

#pragma once

#include "model/Model.h"

#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringList>

#include <atomic>
#include <functional>
#include <optional>
#include <vector>

namespace ncp::backup {

/// One file found in a source.
struct LocalFile
{
    QString sourceId;
    /// Relative to the source root, with `/`.
    QString relativePath;
    QString absolutePath;
    qint64 size = 0;
    double mtime = 0;
    MediaKind kind = MediaKind::Image;
    /// An online-only placeholder (OneDrive / iCloud / Cloud Files); reading it would download it.
    bool onlineOnly = false;
    /// Inside a folder the Nextcloud desktop client syncs (SPEC §5.6): the desktop client uploads it.
    bool syncedByDesktopClient = false;
    /// `.xmp` / `.aae` files next to it with the same base name.
    QStringList sidecars;

    QString name() const { return relativePath.section(u'/', -1); }
};

namespace LocalFiles {

/// The media kind of a file name by its extension (timeline types + TIFF, JPEG XL and RAW); nothing for other files.
/// The app's one classifier of local files: backup, device import and manual uploads (`core::LocalFiles`) use it.
std::optional<MediaKind> kindOf(const QString &fileName);
/// `.xmp` / `.aae`: uploaded next to their photo when the user wants, never media themselves.
bool isSidecar(const QString &fileName);
/// Temporary, partial and system files (`*.part`, `*.tmp`, `~$*`, `.~lock*`, `.DS_Store`, desktop-client
/// placeholders `*.nextcloud`…).
bool isExcludedFileName(const QString &fileName);
/// Hidden folders, catalog previews (Lightroom `.lrdata`), recycle bins, NAS thumbnails.
bool isExcludedFolderName(const QString &folderName);
/// Whether the file is an online-only placeholder (Windows Cloud Files / OneDrive attributes, macOS dataless files).
bool isOnlineOnly(const QString &path);

/// Streams the file through SHA-256 (lower-case hex); empty when it cannot be read. Stops when `cancel` is set.
QString sha256(const QString &path, const std::atomic<bool> *cancel = nullptr);

/// A file is taken only after it has not changed for this long (SPEC §7.17.1).
inline constexpr double stableSeconds = 10;
/// Whether the modification time is at least `stableSeconds` old. Never true for a time in the future: the engine
/// takes such a file when two passes saw it unchanged.
bool isStable(double mtime, double now);

/// A folder offered in setup when it exists (SPEC §7.17.1).
struct SuggestedFolder
{
    QString path;
    QString label;
    /// Suggested but not selected by default (Screenshots).
    bool selectedByDefault = true;
};
std::vector<SuggestedFolder> suggestedFolders();

/// Walk options.
struct WalkOptions
{
    QString sourceId;
    QString root;
    /// Folders never entered (the app's data and cache folders).
    QStringList excludedRoots;
    /// The desktop client's sync folders (files below are reported with `syncedByDesktopClient`).
    QStringList syncFolders;
    bool photos = true;
    bool videos = true;
    const std::atomic<bool> *cancel = nullptr;
};
/// Every media file below `root` (sorted by relative path), with its sidecars.
std::vector<LocalFile> walk(const WalkOptions &options);
/// The folders below `root` the walk would enter (for the folder watcher); stops after `limit`.
QStringList folders(const QString &root, const QStringList &excludedRoots, int limit);

/// Whether `path` is `folder` or lies below it (case-insensitive on Windows and macOS).
bool isWithin(const QString &path, const QString &folder);

} // namespace LocalFiles

/// The Nextcloud desktop client's sync folders (SPEC §5.6), read only and defensively from `nextcloud.cfg`.
namespace DesktopClient {
/// The configuration file of this platform (or `NCP_DESKTOP_CLIENT_CFG` for tests).
QString configPath();
/// Local paths of every sync folder of every account (classic, virtual-files and multi folders).
QStringList syncFolders(const QString &configFile = configPath());
/// server-verify: the sync folder `path` lies in (itself or below it), or an empty string.
QString syncFolderOf(const QString &path, const QStringList &folders);
} // namespace DesktopClient

/// Capture time and pixel size of a local file (SPEC §7.17.4 layer 4): EXIF `DateTimeOriginal` via Exiv2 when built
/// with it (with `OffsetTimeOriginal`, else in this computer's time zone; the server reads it without an offset as UTC,
/// which the matcher's shifted-time rule covers), the QuickTime `mvhd` box for videos, a date in the file name, else
/// the modification time — the server's own order.
struct MediaInfo
{
    double captureTime = 0;
    /// Where the time came from: "exif", "quicktime", "name" or "mtime".
    QString captureSource;
    std::optional<int> pixelWidth;
    std::optional<int> pixelHeight;

    static MediaInfo read(const QString &path, MediaKind kind, double mtime);
    /// `IMG_20240501_123045`, `PXL_20240501_123045123`, `2024-05-01 12.30.45`, Files-app `24-05-01 12-30-45 1234`
    /// (local time).
    static std::optional<double> timeFromName(const QString &fileName);
    /// EXIF `2024:05:01 12:30:45` with an optional offset `+02:00` (else local time).
    static std::optional<double> parseExifTime(const QString &text, const QString &offset = {});
    /// The creation time of a QuickTime/MP4 file (`moov/mvhd`, seconds since 1904, UTC).
    static std::optional<double> quickTimeCreation(const QString &path);
    static bool hasExiv2();
};

} // namespace ncp::backup
