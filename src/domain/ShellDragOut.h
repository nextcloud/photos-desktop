// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// win-shell: what a drag of photos out of the app offers (SPEC §6.4), independent of the platform's drag machinery:
// one entry per photo with a file name that is unique in the drag and valid on every file system, the local file that
// already has its data (the desktop client's copy, an offline file, a cached original), and what to download
// otherwise. On Windows the entries become virtual files: a `FileGroupDescriptorW` (built here, byte for byte, so it
// is tested on every platform) and one `FileContents` stream per file, downloaded only when dropped.

#pragma once

#include "model/Model.h"

#include <QByteArray>
#include <QString>
#include <QStringList>

#include <functional>
#include <vector>

namespace ncp::domain::ShellDragOut {

struct Entry
{
    FileId fileId = 0;
    /// The file name the drop target gets.
    QString name;
    /// A file on this computer with the photo's data (empty: it is downloaded).
    QString localSource;
    /// `localSource` can be offered as it is: its own name is `name`.
    bool direct = false;
    /// The photo's path in the user's tree (or below the DAV root), for the download.
    QString remotePath;
    qint64 size = 0;
    /// Unix seconds: the capture time (else the modification time), the dropped file's modification time.
    double timestamp = 0;
};

/// A name that every file system takes: no `\ / : * ? " < > |` or control characters, no trailing dots or spaces, no
/// reserved Windows device names (`CON`, `NUL`, `COM1`…), at most 200 characters (the extension kept).
QString safeName(const QString &name);
/// `name`, or `name (2)`, `name (3)`… — the first that is not in `taken` (compared case-insensitively).
QString uniqueName(const QString &name, const QStringList &taken);

/// The entries for these items. `localCopy` returns a file that has the item's data, or an empty string.
std::vector<Entry> plan(const std::vector<MediaItem> &items, const std::function<QString(const MediaItem &)> &localCopy);
/// How many entries need a download.
int downloadsNeeded(const std::vector<Entry> &entries);

/// Windows FILETIME (100 ns since 1601-01-01 UTC) of a Unix time.
quint64 windowsFileTime(double unixSeconds);

/// Size of one FILEDESCRIPTORW and the offsets of its fields (as in the Windows SDK's shlobj_core.h).
inline constexpr int descriptorSize = 592;
inline constexpr int descriptorFlagsOffset = 0;
inline constexpr int descriptorAttributesOffset = 36;
inline constexpr int descriptorWriteTimeOffset = 56;
inline constexpr int descriptorSizeHighOffset = 64;
inline constexpr int descriptorSizeLowOffset = 68;
inline constexpr int descriptorNameOffset = 72;
inline constexpr int descriptorNameChars = 260;
/// FD_ATTRIBUTES | FD_WRITESTIME | FD_FILESIZE | FD_PROGRESSUI.
inline constexpr quint32 descriptorFlags = 0x0004 | 0x0020 | 0x0040 | 0x4000;

/// A `FILEGROUPDESCRIPTORW` (little-endian): the count, then one descriptor per entry with its name, size,
/// modification time and normal attributes.
QByteArray fileGroupDescriptor(const std::vector<Entry> &entries);

} // namespace ncp::domain::ShellDragOut
