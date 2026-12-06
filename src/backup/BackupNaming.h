// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// File and folder names of backed-up files (SPEC §7.17.1 destination, Apple §7.18.2; the Files app's scheme in
// docs/reference/apple-app/nextcloud-ios-and-nextcloudkit.md §4.2). Ported from photos-apple:
// PhotosBackup/BackupNaming.swift.

#pragma once

#include <QDateTime>
#include <QString>
#include <QTimeZone>

#include <optional>

namespace ncp::backup {

enum class Subfolders { None, Year, YearMonth, YearMonthDay };
QString toString(Subfolders subfolders);
Subfolders subfoldersFromString(const QString &text);

struct Naming
{
    enum class Style { Original, FilesApp };
    Style style = Style::Original;
    /// "Photo " / "Video " before the Files-app name.
    bool typePrefix = false;
    /// The Files app's custom mask (DD, MMM, MM, YYYY, YY, HH, hh, mm, ss, ampm); empty for `yy-MM-dd HH-mm-ss`.
    QString mask;
    bool operator==(const Naming &) const = default;
};

namespace BackupNaming {

/// Marks an edited version where the name has no `IMG_E1234` form; `BackupMatcher::isEditedName` recognises it.
inline const QString editedSuffix = QStringLiteral(" (edited)");

/// Target folder including the date subfolders (by capture date in `zone`, the local time by default).
QString folder(const QString &base, Subfolders subfolders, double captureTime, const QTimeZone &zone = QTimeZone::systemTimeZone());

/// The first run of digits in an original file name (`IMG_1234.HEIC` → `1234`).
std::optional<QString> number(const QString &originalName);

bool isAppleEditedName(const QString &originalName);

/// A number (0…9999) that is always the same for a file's content, from its SHA-256: the `counter` of a file whose
/// name has no digits. The Files app counts up there; a number that depends on the pass would give the same file
/// another name in the next pass (uploaded twice after an interruption).
int stableCounter(const QString &sha256);

/// Name of the uploaded file. `counter` gives the number when the original name has none; it must be the same every
/// time the file is named (`stableCounter`).
QString fileName(const QString &originalName, const QString &fileExtension, bool isVideo, double captureTime,
                 const Naming &naming, int counter = 0, const QTimeZone &zone = QTimeZone::systemTimeZone());

/// Files app mask tokens: DD, MMM, MM, YYYY, YY, HH, hh, mm, ss, ampm.
QString applyMask(const QString &mask, const QDateTime &date);

/// `name (2).ext` for the n-th conflict (n ≥ 2); never overwrite in backup (Apple §7.18.4 layer 5).
QString conflictName(const QString &name, int n);

} // namespace BackupNaming

} // namespace ncp::backup
