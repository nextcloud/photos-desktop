// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Uploads local files into the user's files (SPEC §7.16 via Apple §7.17): one WebDAV PUT for files up to 10 MB,
// Nextcloud chunking v2 above (MKCOL `uploads/<uid>/<id>`, numbered chunk PUTs with `Destination` and
// `OC-Total-Length`, the final MOVE of `.file`). `X-OC-MTime`/`X-OC-CTime` from the file, `OC-Checksum: SHA256:<hex>`,
// a taken name gets " (2)", " (3)"… and nothing is ever overwritten (`If-None-Match: *`, `Overwrite: F`).
// Blocking; for worker threads. Cancellable through the CancelToken.
// The one uploader of the app: manual uploads use `upload()` (a taken name gets the next free one), the backup
// (SPEC §7.17.4 layer 5) decides the name itself and uses `uploadTo()` (exactly this path, never overwritten).
// Ported from photos-apple: PhotosNetworking/Upload/Uploader.swift (manual-upload path, `ConflictPolicy.rename`).

#pragma once

#include "Client.h"
#include "model/Model.h"

#include <QMap>

#include <functional>
#include <optional>

namespace ncp::net {

/// The result of an upload.
struct UploadedFile
{
    FileId fileId = 0;
    /// Path below the user's files, e.g. `/Photos/IMG_1 (2).jpg`.
    QString path;
    QString etag;
    /// Bytes on the server (-1 when the server did not say).
    qint64 size = -1;
    /// The file was found there already (same name and size); nothing was sent.
    bool alreadyThere = false;
    /// The server's checksums of the file (`oc:checksums`), lower-case `type:hex` (`sha256:…`); empty when it has none.
    QStringList checksums;

    /// Whether the server lists this SHA-256 (lower- or upper-case hex) among the file's checksums: the content is the
    /// same, whatever the name or size say.
    bool hasSha256(const QString &sha256) const;
};

class Uploader
{
public:
    /// Bytes of the file the server has, and the file's size.
    using Progress = std::function<void(qint64 sent, qint64 total)>;

    explicit Uploader(ServerConnection connection, CancelTokenPtr cancel = {});

    /// Files above this size are uploaded in chunks.
    qint64 chunkThreshold = 10 * 1024 * 1024;
    qint64 chunkSize = 10 * 1024 * 1024;
    /// Sends `OC-Checksum` (reads the file once more before the upload).
    bool checksum = true;
    /// Transfer timeout of one PUT (a file or a chunk): this long without any data moving ends it.
    int timeoutMs = 120'000;
    /// The stall watchdog ends a PUT this long after the transfer timeout should have (see `send`).
    int stallGraceMs = 15'000;

    /// Per-upload facts the caller already knows.
    struct Options
    {
        /// Unix seconds; goes out as `X-OC-MTime` and `X-OC-CTime`.
        std::optional<qint64> modifiedAt;
        /// Lower-case hex SHA-256 of the file when the caller computed it already (not read again).
        QString sha256;
    };

    /// Uploads `localFile` to `<folder>/<fileName>` (the folder is created when missing). A taken name is never
    /// overwritten: the file gets the next free name — unless a taken name holds this very file (same size and the
    /// checksum this upload sends: an earlier attempt whose answer got lost), which is returned as `alreadyThere`.
    /// `modifiedAt` (Unix seconds) goes out as `X-OC-MTime`.
    /// Throws `NetworkError` (Cancelled after `cancel()`; `LocalFile` when the file cannot be read).
    UploadedFile upload(const QString &localFile, const QString &folder, const QString &fileName,
                        std::optional<qint64> modifiedAt, const Progress &progress = {}) const;

    /// Uploads `localFile` to exactly `path` (its folder must exist, see `ensureFolder`). Never overwrites: a file
    /// that is there already makes it throw `PreconditionFailed` (412) — unless it is this upload whose answer got
    /// lost: the server lists the checksum this upload sent (a file of the same size alone is not enough).
    /// Plain PUT up to `chunkThreshold`, chunked v2 with resume above.
    UploadedFile uploadTo(const QString &localFile, const QString &path, const Options &options,
                          const Progress &progress = {}) const;

    /// Creates the folder (and its parents) when it is missing.
    void ensureFolder(const QString &folder) const;
    /// A file's id, size, ETag and checksums; nothing when there is no file at `path`. Throws other errors.
    std::optional<UploadedFile> stat(const QString &path) const;
    /// The file at `path` when the server lists it with exactly this size and a file id — and, when `sha256` is given,
    /// with that SHA-256 among its checksums; nothing otherwise (also on errors). Used to settle lost answers.
    std::optional<UploadedFile> existingFile(const QString &path, qint64 size, const QString &sha256 = {}) const;

    /// Removes the upload folders this uploader left on the server for `localFile` → any destination. Best effort.
    void abandonChunks(const QString &uploadFolderName) const;

    // MARK: Pure helpers (unit-tested)

    /// `IMG_1.jpg` → `IMG_1 (2).jpg`; number 1 is the name itself.
    static QString numberedName(const QString &fileName, int number);
    /// `OC-FileId` is the numeric id zero-padded and followed by the instance id, e.g. `00000123ocabcdef`.
    static std::optional<FileId> parseFileId(const QByteArray &header);
    /// Lower-case hex SHA-256 of a file; empty when it cannot be read or the work was cancelled.
    static QString sha256(const QString &file, const CancelTokenPtr &cancel = {});
    /// Chunking v2 allows 10 000 chunks; very large files get bigger chunks.
    static qint64 effectiveChunkSize(qint64 size, qint64 chunkSize);
    static int chunkCount(qint64 size, qint64 chunkSize);
    /// The same file going to the same place always uses the same upload folder, so an interrupted upload continues.
    static QString uploadFolderName(const QString &path, qint64 size, qint64 chunkSize, const QString &fingerprint);
    static QString joinPath(const QString &folder, const QString &name);
    /// `oc:checksums` (`<oc:checksum>SHA1:… MD5:… SHA256:…</oc:checksum>`, one or more elements) → lower-case
    /// `type:hex` entries.
    static QStringList parseChecksums(const dav::XmlNode *checksums);
    /// How often an upload looks for a free name again after the server said the name was taken meanwhile.
    static constexpr int maxNameAttempts = 3;

private:
    struct Target
    {
        QString path;
        qint64 size = 0;
        QList<std::pair<QByteArray, QByteArray>> headers;
        QString digest;
        /// Stands in for the checksum in the upload folder's name when none was computed.
        QString fingerprint;
    };

    Target makeTarget(const QString &localFile, const Options &options) const;
    /// PUT or chunked, then the file's id.
    UploadedFile transfer(const QString &localFile, const Target &target, const Progress &progress) const;
    /// The first name that is free. A taken name that holds the target's content (size and checksum) ends the search
    /// too: `mine` is that file then.
    QString freePath(const QString &fileName, const QString &folder, const Target &target,
                     std::optional<UploadedFile> *mine) const;
    Response putWhole(const QString &localFile, const Target &target, const Progress &progress) const;
    Response putChunked(const QString &localFile, const Target &target, const QString &fingerprint,
                        const Progress &progress) const;
    Response assemble(const QString &name, const Target &target, const QList<std::pair<QByteArray, QByteArray>> &headers) const;
    QMap<int, qint64> existingChunks(const QUrl &folder) const;
    UploadedFile finish(const QString &path, const Response &response) const;
    /// Sends one request with a body device and reports the bytes sent; never retried (the body is consumed).
    Response send(Request request, const std::function<void(qint64)> &sent = {}) const;
    QUrl uploadFolderUrl(const QString &name) const;

    DavClient m_dav;
    CancelTokenPtr m_cancel;
};

} // namespace ncp::net
