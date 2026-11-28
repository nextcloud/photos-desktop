// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "BackupUploader.h"
#include "BackupNaming.h"

#include <QCryptographicHash>
#include <QFile>
#include <QHash>
#include <QLoggingCategory>

#include <cctype>
#include <cmath>

Q_LOGGING_CATEGORY(lcBackupUpload, "ncp.backup.upload")

using namespace Qt::StringLiterals;

namespace ncp::backup {

using net::NetworkError;

BackupUploader::BackupUploader(net::DavClient dav)
    : m_dav(std::move(dav))
{
}

FileId BackupUploader::parseFileId(const QByteArray &header)
{
    qsizetype end = 0;
    while (end < header.size() && std::isdigit(static_cast<unsigned char>(header.at(end))))
        ++end;
    return end > 0 ? header.left(end).toLongLong() : 0;
}

QString BackupUploader::uploadFolderName(const Job &job, const QString &destination)
{
    const QByteArray key = job.localPath.toUtf8() + '\n' + destination.toUtf8() + '\n' + QByteArray::number(job.size) + '\n' +
                           job.sha256.toLatin1();
    return u"ncp-backup-"_s + QString::fromLatin1(QCryptographicHash::hash(key, QCryptographicHash::Sha256).toHex().left(24));
}

std::optional<UploadedFile> BackupUploader::stat(const QString &path) const
{
    try {
        const auto resources = m_dav.propfind(m_dav.connection().filesUrl(path), 0,
                                              {dav::prop::fileId, dav::prop::size, dav::prop::contentLength, dav::prop::etag});
        if (resources.empty())
            return std::nullopt;
        const auto &r = resources.front();
        UploadedFile file;
        file.path = path;
        file.fileId = r.toInt64(dav::prop::fileId).value_or(0);
        file.size = r.toInt64(dav::prop::size).value_or(r.toInt64(dav::prop::contentLength).value_or(-1));
        file.etag = r.string(dav::prop::etag).value_or(QString()).remove(u'"');
        return file;
    } catch (const NetworkError &error) {
        if (error.kind() == NetworkError::Kind::NotFound)
            return std::nullopt;
        throw;
    }
}

std::optional<UploadedFile> BackupUploader::existingFile(const QString &path, qint64 size) const
{
    auto file = stat(path);
    if (!file || file->size != size)
        return std::nullopt;
    file->alreadyThere = true;
    return file;
}

void BackupUploader::ensureFolder(const QString &folder)
{
    if (m_createdFolders.contains(folder))
        return;
    m_dav.mkcolRecursive(folder);
    m_createdFolders.insert(folder);
}

UploadedFile BackupUploader::upload(const Job &job, const Progress &progress, const std::atomic<bool> *cancel)
{
    ensureFolder(job.folder);
    // Layer 5: the destination's name. Same size → this file; different → the next free "name (n).ext".
    QString name = job.fileName;
    for (int n = 2;; ++n) {
        const QString destination = job.folder + u'/' + name;
        if (!job.reserved.contains(name)) {
            const auto existing = stat(destination);
            if (!existing)
                break;
            if (existing->size == job.size) {
                UploadedFile found = *existing;
                found.alreadyThere = true;
                return found;
            }
        }
        if (n > 999)
            throw NetworkError(NetworkError::Kind::Conflict, u"No free file name"_s, 409);
        name = BackupNaming::conflictName(job.fileName, n);
    }
    const QString destination = job.folder + u'/' + name;
    if (job.size >= chunkedThreshold)
        return putChunked(job, destination, progress, cancel);
    return put(job, destination, progress);
}

UploadedFile BackupUploader::finish(const QString &destination, const net::Response &response, qint64 size)
{
    UploadedFile file;
    file.path = destination;
    file.size = size;
    file.fileId = parseFileId(response.header("OC-FileId"));
    file.etag = QString::fromUtf8(response.header("OC-ETag").isEmpty() ? response.header("ETag") : response.header("OC-ETag")).remove(u'"');
    if (file.fileId == 0) {
        // Some servers (or a MOVE through a proxy) leave the header out: ask.
        if (const auto found = stat(destination)) {
            file.fileId = found->fileId;
            file.etag = found->etag;
        }
    }
    return file;
}

UploadedFile BackupUploader::put(const Job &job, const QString &destination, const Progress &progress)
{
    QFile file(job.localPath);
    if (!file.open(QIODevice::ReadOnly))
        throw NetworkError(NetworkError::Kind::Transport, u"The file could not be read."_s);
    net::Request request;
    request.method = "PUT";
    request.url = m_dav.connection().filesUrl(destination);
    request.headers = m_dav.connection().standardHeaders();
    request.header("Content-Type", "application/octet-stream");
    request.header("Content-Length", QByteArray::number(job.size));
    request.header("OC-Checksum", "SHA256:" + job.sha256.toLatin1());
    request.header("X-OC-MTime", QByteArray::number(qint64(std::floor(job.captureTime))));
    request.header("X-OC-CTime", QByteArray::number(qint64(std::floor(job.captureTime))));
    // Never overwrite: a file that appeared since the check makes this fail with 412, and the next pass looks again.
    request.header("If-None-Match", "*");
    request.bodyDevice = &file;
    request.timeoutMs = 120'000;
    const auto response = m_dav.send(request);
    net::HttpClient::throwIfError(response);
    if (progress)
        progress(job.size, job.size);
    return finish(destination, response, job.size);
}

UploadedFile BackupUploader::putChunked(const Job &job, const QString &destination, const Progress &progress,
                                        const std::atomic<bool> *cancel)
{
    const auto &connection = m_dav.connection();
    const QString folderPath = u"uploads/"_s + connection.userId + u'/' + uploadFolderName(job, destination);
    const QUrl folderUrl = connection.davUrl(folderPath);
    const QUrl destinationUrl = connection.filesUrl(destination);
    const QByteArray destinationHeader = destinationUrl.toEncoded();
    const qint64 chunks = std::max<qint64>(1, (job.size + chunkSize - 1) / chunkSize);

    // Resume: the chunks the server has with the right size are not sent again.
    QHash<QString, qint64> existing;
    try {
        for (const auto &resource : m_dav.propfind(folderUrl, 1, {dav::prop::contentLength, dav::prop::size})) {
            const QString name = resource.lastPathComponent();
            existing.insert(name, resource.toInt64(dav::prop::contentLength).value_or(resource.toInt64(dav::prop::size).value_or(-1)));
        }
    } catch (const NetworkError &error) {
        if (error.kind() != NetworkError::Kind::NotFound)
            throw;
        net::Request mkcol;
        mkcol.method = "MKCOL";
        mkcol.url = folderUrl;
        mkcol.headers = connection.standardHeaders();
        mkcol.header("Destination", destinationHeader);
        net::HttpClient::throwIfError(m_dav.send(mkcol));
    }

    QFile file(job.localPath);
    if (!file.open(QIODevice::ReadOnly))
        throw NetworkError(NetworkError::Kind::Transport, u"The file could not be read."_s);
    qint64 sent = 0;
    for (qint64 index = 1; index <= chunks; ++index) {
        if (cancel && cancel->load())
            throw NetworkError(NetworkError::Kind::Cancelled);
        const qint64 offset = (index - 1) * chunkSize;
        const qint64 length = std::min(chunkSize, job.size - offset);
        const QString chunkName = u"%1"_s.arg(index, 5, 10, QLatin1Char('0'));
        if (existing.value(chunkName, -1) == length) {
            sent += length;
            continue;
        }
        if (!file.seek(offset))
            throw NetworkError(NetworkError::Kind::Transport, u"The file could not be read."_s);
        net::Request request;
        request.method = "PUT";
        request.url = connection.davUrl(folderPath + u'/' + chunkName);
        request.headers = connection.standardHeaders();
        request.header("Destination", destinationHeader);
        request.header("OC-Total-Length", QByteArray::number(job.size));
        request.header("Content-Type", "application/octet-stream");
        request.body = file.read(length);
        if (request.body.size() != length)
            throw NetworkError(NetworkError::Kind::Transport, u"The file could not be read."_s);
        request.timeoutMs = 120'000;
        request.retry = true;
        net::HttpClient::throwIfError(m_dav.send(request));
        sent += length;
        if (progress)
            progress(sent, job.size);
    }

    net::Request move;
    move.method = "MOVE";
    move.url = connection.davUrl(folderPath + u"/.file"_s);
    move.headers = connection.standardHeaders();
    move.header("Destination", destinationHeader);
    move.header("Overwrite", "F");
    move.header("OC-Total-Length", QByteArray::number(job.size));
    move.header("OC-Checksum", "SHA256:" + job.sha256.toLatin1());
    move.header("X-OC-MTime", QByteArray::number(qint64(std::floor(job.captureTime))));
    move.header("X-OC-CTime", QByteArray::number(qint64(std::floor(job.captureTime))));
    move.timeoutMs = 600'000;
    try {
        const auto response = m_dav.send(move);
        net::HttpClient::throwIfError(response);
        return finish(destination, response, job.size);
    } catch (const NetworkError &error) {
        // A lost answer to the MOVE is settled by looking at the destination (Apple §7.18.6).
        if (error.kind() == NetworkError::Kind::TimedOut || error.kind() == NetworkError::Kind::Transport) {
            if (auto done = existingFile(destination, job.size)) {
                done->alreadyThere = false;
                return *done;
            }
        }
        throw;
    }
}

} // namespace ncp::backup
