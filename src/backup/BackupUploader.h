// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Uploads of the backup (SPEC §8.1.4 layer 5, §8.1.5 large files): the destination check before each PUT (same size →
// already there; different → `name (2).ext`, never overwrite), a plain PUT, and chunked upload v2 for large files
// that resumes from the chunks the server already has. Every upload sends `OC-Checksum: SHA256:<hex>` and
// `X-OC-MTime` (the capture time, as the Apple app does). Blocking; for the backup thread.
// Kept apart from the manual-upload code on purpose, so the two can be unified later.
// Ported in spirit from photos-apple: PhotosNetworking/Upload/Uploader.swift, PhotosBackup/BackupEngine+Upload.swift.

#pragma once

#include "net/Client.h"
#include "model/Model.h"

#include <QSet>
#include <QString>

#include <atomic>
#include <functional>
#include <optional>

namespace ncp::backup {

struct UploadedFile
{
    /// Path in the user's files (`/Photos/2026/05/IMG_1.JPG`).
    QString path;
    FileId fileId = 0;
    QString etag;
    qint64 size = 0;
    /// The destination check found the file there already (same name, same size): nothing was sent.
    bool alreadyThere = false;
};

class BackupUploader
{
public:
    explicit BackupUploader(net::DavClient dav);

    /// Files from this size on go in chunks (chunking v2).
    static constexpr qint64 chunkedThreshold = 100LL * 1024 * 1024;
    static constexpr qint64 chunkSize = 10LL * 1024 * 1024;

    struct Job
    {
        QString localPath;
        /// Destination folder in the user's files.
        QString folder;
        QString fileName;
        qint64 size = 0;
        double captureTime = 0;
        QString sha256;
        /// Names other uploads of this pass reserved.
        QSet<QString> reserved;
    };
    using Progress = std::function<void(qint64 sent, qint64 total)>;

    /// Uploads or finds the file. Throws `net::NetworkError`.
    UploadedFile upload(const Job &job, const Progress &progress = {}, const std::atomic<bool> *cancel = nullptr);

    /// The file at `path` when it exists with this size.
    std::optional<UploadedFile> existingFile(const QString &path, qint64 size) const;
    /// A file's facts (`oc:fileid`, size, ETag); nothing when it is not there.
    std::optional<UploadedFile> stat(const QString &path) const;

    /// The numeric file id of an `OC-FileId` header (`00000042ocabc…` → 42).
    static FileId parseFileId(const QByteArray &header);
    /// The name of the chunk upload folder: stable for the same file and destination, so an interrupted upload resumes.
    static QString uploadFolderName(const Job &job, const QString &destination);

private:
    void ensureFolder(const QString &folder);
    UploadedFile put(const Job &job, const QString &destination, const Progress &progress);
    UploadedFile putChunked(const Job &job, const QString &destination, const Progress &progress, const std::atomic<bool> *cancel);
    UploadedFile finish(const QString &destination, const net::Response &response, qint64 size);

    net::DavClient m_dav;
    QSet<QString> m_createdFolders;
};

} // namespace ncp::backup
