// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The files of one or more exports the user picked for Import Library… (SPEC-2026-11-27 §7.1 row §15.7, Apple §15.7):
// unpacked folders, ZIP parts (read in place, never unpacked as a whole), or folders holding them. Exports of several
// services can be picked together; the source adapters (`LibraryImportPlanner`) tell them apart by their files.
// Blocking; for a worker thread. Ported from photos-apple: PhotosBackup/Import/ExportFiles.swift.

#pragma once

#include "LibraryImportZip.h"
#include "model/Model.h"

#include <QStringList>

#include <atomic>
#include <memory>
#include <optional>
#include <vector>

namespace ncp::backup {

/// One file of an export.
struct LibraryImportFile
{
    /// Path below the export's root (`Google Photos/Trip/IMG_1.jpg`), the same whichever ZIP part holds it.
    QString path;
    quint64 size = 0;
    /// Index into the archives for a file inside a ZIP part, else -1.
    int archive = -1;
    int entry = -1;
    /// Location on disk for a file of an unpacked export.
    QString localPath;

    QString name() const { return path.section(u'/', -1); }
    QString directory() const { return path.contains(u'/') ? path.section(u'/', 0, -2) : QString(); }
    /// Lower case, without the dot.
    QString extension() const;
};

class LibraryImportFiles
{
public:
    /// Opens what the user picked: folders (searched for files and ZIP parts) and ZIP files. ZIPs that cannot be read
    /// are named in `problems`.
    static std::unique_ptr<LibraryImportFiles> open(const QStringList &paths, const std::atomic<bool> *cancel = nullptr,
                                                    QStringList *problems = nullptr);

    const std::vector<LibraryImportFile> &files() const { return m_files; }

    /// The content of a small file (sidecars, CSV files); empty with `error` set when it is bigger than `limit`.
    QByteArray data(const LibraryImportFile &file, quint64 limit = 4 << 20, QString *error = nullptr) const;
    /// A file on disk with the content: the export's own file, or one unpacked into `directory` (`isTemporary`: the
    /// caller removes it). One file at a time is unpacked.
    QString materialize(const LibraryImportFile &file, const QString &directory, bool *isTemporary,
                        const std::atomic<bool> *cancel = nullptr, QString *error = nullptr) const;

    /// Strips everything up to `Takeout/`, so the parts of a split Google export agree on the paths.
    static QString relativePath(const QString &path);
    /// Photos and videos the server's Photos app shows; other files of an export (HTML, JSON, CSV) are not.
    static std::optional<MediaKind> kindOf(const QString &name);
    /// Files of an export that describe it (indexes, web pages), not photos the import left out.
    static bool isDocumentExtension(const QString &extension);

private:
    std::vector<std::unique_ptr<LibraryImportZip>> m_archives;
    std::vector<LibraryImportFile> m_files;
};

} // namespace ncp::backup
