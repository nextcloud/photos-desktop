// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// ZIP parts of an export read in place (SPEC-2026-11-27 §7.1 row §15.7, Apple §15.7 "Choosing"): the directory is
// listed once, one entry at a time is read into memory (sidecars, CSV files) or unpacked to a file (a photo to upload),
// so an export of any size needs no more free space than its biggest video. ZIP64 as the library supports it. Uses
// minizip's `unzip.h` API (zlib's minizip or minizip-ng's compatibility layer) with Qt file I/O (Unicode paths on
// Windows); without minizip (`NCP_HAVE_MINIZIP` undefined) `available()` is false and every open fails. Ported in
// spirit from photos-apple: PhotosBackup/Import/ZipReader.swift.

#pragma once

#include <QByteArray>
#include <QMutex>
#include <QString>

#include <atomic>
#include <vector>

namespace ncp::backup {

class LibraryImportZip
{
public:
    struct Entry
    {
        QString path;
        quint64 size = 0;
        bool isDirectory = false;
        /// Where the entry's header is in the central directory (to go back to it).
        quint64 directoryPosition = 0;
        quint64 number = 0;
    };

    /// Whether the app was built with minizip.
    static bool available();

    explicit LibraryImportZip(const QString &path);
    ~LibraryImportZip();
    LibraryImportZip(const LibraryImportZip &) = delete;
    LibraryImportZip &operator=(const LibraryImportZip &) = delete;

    bool isOpen() const { return m_zip != nullptr; }
    QString path() const { return m_path; }
    QString errorString() const { return m_error; }
    const std::vector<Entry> &entries() const { return m_entries; }

    /// The entry's content when it is at most `limit` bytes; empty with `error` set otherwise.
    QByteArray data(const Entry &entry, quint64 limit, QString *error = nullptr);
    /// Unpacks the entry to `target` (overwritten). Stops when `cancel` is set.
    bool extract(const Entry &entry, const QString &target, const std::atomic<bool> *cancel = nullptr, QString *error = nullptr);

    /// Writes a ZIP with these files (for tests and fixtures).
    static bool write(const QString &path, const QList<std::pair<QString, QByteArray>> &files);

private:
    bool open(const Entry &entry, QString *error);
    QString m_path;
    QString m_error;
    void *m_zip = nullptr;
    std::vector<Entry> m_entries;
    QMutex m_mutex;
};

} // namespace ncp::backup
