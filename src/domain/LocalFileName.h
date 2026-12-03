// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// File names from the server made safe for this computer: a name the server sends (`nc:file-name`, the last segment of
// a path) becomes one plain file name inside the folder the user chose — never a path, never `..`, never a device name.

#pragma once

#include <QString>

namespace ncp::domain::LocalFileName {

/// One file name for `serverName`: its last segment (after `/` or `\`), without a drive prefix, control characters,
/// `\ / : * ? " < > |`, leading spaces or trailing dots and spaces, not a reserved Windows device name (`CON`,
/// `NUL.jpg`, `COM1`…), at most 200 characters (the extension kept). Nothing usable left (empty, `.`, `..`):
/// `photo-<fileId>`.
QString sanitized(const QString &serverName, qint64 fileId);

/// Whether `path` is `folder` itself or lies below it (after `.`/`..` are resolved; no file system access).
bool isInside(const QString &folder, const QString &path);

/// `folder/name`, or `folder/name (2).ext`, `(3)`… — the first that does not exist yet.
QString uniquePath(const QString &folder, const QString &name);

} // namespace ncp::domain::LocalFileName
