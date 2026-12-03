// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Rename… for a selection (SPEC-2026-11-27 §7.1 row §16.4.2, Apple §16.4.2): file names from a pattern, `{date} {place}
// {counter}` → `2024-06-14 Rome 001.jpg`. Tokens: `{name}` (the name without extension), `{date}` (yyyy-MM-dd),
// `{time}` (HH-mm-ss), `{year}`, `{month}`, `{day}`, `{hour}`, `{minute}`, `{second}`, `{place}`, `{country}`,
// `{counter}` and
// `{counter:N}` (N digits, zero-padded; default 3). Times are the recorded wall-clock times (the capture time in the
// photo's own offset, else UTC, as Nextcloud reads an EXIF time without offset). The counter follows the capture time;
// names taken in the folder or within the batch get " (2)"; forbidden characters become "-"; the extension stays.
// Unknown tokens stay as typed, so a typo shows in the preview. Pure.
// Ported from photos-apple: PhotosDomain/Organize/BatchFixes.swift (`RenamePattern`).

#pragma once

#include "model/Model.h"

#include <QHash>
#include <QList>
#include <QSet>
#include <QString>

#include <optional>

namespace ncp::domain::BatchRename {

/// What the pattern needs of a file.
struct File
{
    FileId fileId = 0;
    /// Current name with extension.
    QString name;
    /// Folder path (`/Photos/2024`).
    QString folder;
    /// Capture time (Unix seconds) and its UTC offset (seconds) when known.
    double time = 0;
    std::optional<int> offset;
    QString place;
    QString country;
};

/// The tokens offered as buttons.
QStringList tokens();

/// The name without extension for one file.
QString render(const QString &pattern, const File &file, int counter);

/// The new names (with extension) by file id. `existing` are the other files' names per folder (case-insensitive);
/// a file's own current name never counts as taken.
QHash<FileId, QString> names(const QString &pattern, const QList<File> &files, int start = 1,
                             const QHash<QString, QSet<QString>> &existing = {});

/// A name the server takes: forbidden characters become "-", spaces collapse, no leading or trailing spaces, dots,
/// dashes or underscores; at most 200 characters; `fallback` when nothing is left.
QString sanitized(const QString &name, const QString &fallback);

/// `IMG_1.jpg` → `IMG_1`, `jpg`.
QString baseName(const QString &name);
QString extension(const QString &name);

} // namespace ncp::domain::BatchRename
