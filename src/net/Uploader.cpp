// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Uploader.h"
#include "Bandwidth.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QNetworkReply>
#include <QTimer>

#include <algorithm>

Q_LOGGING_CATEGORY(lcUpload, "ncp.upload")

using namespace Qt::StringLiterals;

namespace ncp::net {

namespace p = dav::prop;
using Headers = QList<std::pair<QByteArray, QByteArray>>;

namespace {
const dav::QName &checksumsProperty()
{
    static const dav::QName name = p::oc(u"checksums");
    return name;
}
} // namespace

bool UploadedFile::hasSha256(const QString &sha256) const
{
    if (sha256.isEmpty())
        return false;
    return checksums.contains(u"sha256:"_s + sha256.toLower());
}

Uploader::Uploader(ServerConnection connection, CancelTokenPtr cancel)
    : m_dav(std::move(connection), cancel)
    , m_cancel(std::move(cancel))
{
}

// MARK: - Helpers

QString Uploader::numberedName(const QString &fileName, int number)
{
    if (number <= 1)
        return fileName;
    const qsizetype dot = fileName.lastIndexOf(u'.');
    // A leading dot (".hidden") or none: the number goes at the end.
    if (dot <= 0)
        return fileName + u" (%1)"_s.arg(number);
    return fileName.left(dot) + u" (%1)"_s.arg(number) + fileName.mid(dot);
}

std::optional<FileId> Uploader::parseFileId(const QByteArray &header)
{
    qsizetype digits = 0;
    while (digits < header.size() && header.at(digits) >= '0' && header.at(digits) <= '9')
        ++digits;
    if (digits == 0)
        return std::nullopt;
    bool ok = false;
    const FileId id = header.left(digits).toLongLong(&ok);
    return ok ? std::optional(id) : std::nullopt;
}

QString Uploader::sha256(const QString &file, const CancelTokenPtr &cancel)
{
    QFile input(file);
    if (!input.open(QIODevice::ReadOnly))
        return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    QByteArray buffer;
    while (!input.atEnd()) {
        if (cancel && cancel->isCancelled())
            return {};
        buffer = input.read(4 * 1024 * 1024);
        if (buffer.isEmpty() && input.error() != QFileDevice::NoError)
            return {};
        hash.addData(buffer);
    }
    return QString::fromLatin1(hash.result().toHex());
}

qint64 Uploader::effectiveChunkSize(qint64 size, qint64 chunkSize)
{
    return std::max(chunkSize, (size + 9'999) / 10'000);
}

int Uploader::chunkCount(qint64 size, qint64 chunkSize)
{
    if (chunkSize <= 0)
        return 1;
    return int(std::max<qint64>(1, (size + chunkSize - 1) / chunkSize));
}

QString Uploader::uploadFolderName(const QString &path, qint64 size, qint64 chunkSize, const QString &fingerprint)
{
    const QByteArray key = (path + u'|' + QString::number(size) + u'|' + QString::number(chunkSize) + u'|' + fingerprint).toUtf8();
    return u"photos-"_s + QString::fromLatin1(QCryptographicHash::hash(key, QCryptographicHash::Sha256).left(16).toHex());
}

QString Uploader::joinPath(const QString &folder, const QString &name)
{
    QString base = folder.isEmpty() ? u"/"_s : folder;
    if (!base.startsWith(u'/'))
        base.prepend(u'/');
    if (!base.endsWith(u'/'))
        base += u'/';
    return base + name;
}

QStringList Uploader::parseChecksums(const dav::XmlNode *checksums)
{
    QStringList result;
    if (!checksums)
        return result;
    QStringList texts{checksums->value};
    for (const auto &child : checksums->children)
        texts.append(child.value);
    for (const auto &text : texts) {
        for (const auto &part : text.split(u' ', Qt::SkipEmptyParts)) {
            const QString entry = part.trimmed().toLower();
            const qsizetype colon = entry.indexOf(u':');
            if (colon > 0 && colon < entry.size() - 1)
                result.append(entry);
        }
    }
    return result;
}

QUrl Uploader::uploadFolderUrl(const QString &name) const
{
    return m_dav.connection().davUrl(u"uploads/"_s + m_dav.connection().userId + u'/' + name);
}

// MARK: - Upload

Uploader::Target Uploader::makeTarget(const QString &localFile, const Options &options) const
{
    const QFileInfo info(localFile);
    if (!info.isFile() || !info.isReadable())
        throw NetworkError(NetworkError::Kind::LocalFile,
                           QCoreApplication::translate("Uploader", "The file cannot be read."));
    Target target;
    target.size = info.size();
    target.headers.append(std::pair<QByteArray, QByteArray>("X-NC-WebDAV-Auto-Mkcol", "1"));
    if (options.modifiedAt) {
        const QByteArray seconds = QByteArray::number(*options.modifiedAt);
        target.headers.append({"X-OC-MTime", seconds});
        target.headers.append({"X-OC-CTime", seconds});
    }
    if (!options.sha256.isEmpty()) {
        target.digest = options.sha256.toLower();
    } else if (checksum) {
        target.digest = sha256(localFile, m_cancel);
        if (m_cancel && m_cancel->isCancelled())
            throw NetworkError(NetworkError::Kind::Cancelled);
    }
    if (!target.digest.isEmpty())
        target.headers.append({"OC-Checksum", "SHA256:" + target.digest.toLatin1()});
    target.fingerprint = !target.digest.isEmpty()
                             ? target.digest
                             : QString::number(target.size) + u'-' + QString::number(info.lastModified().toSecsSinceEpoch());
    return target;
}

UploadedFile Uploader::transfer(const QString &localFile, const Target &target, const Progress &progress) const
{
    const Response response = target.size > chunkThreshold ? putChunked(localFile, target, target.fingerprint, progress)
                                                           : putWhole(localFile, target, progress);
    UploadedFile file = finish(target.path, response);
    file.size = target.size;
    return file;
}

UploadedFile Uploader::upload(const QString &localFile, const QString &folder, const QString &fileName,
                              std::optional<qint64> modifiedAt, const Progress &progress) const
{
    Target target = makeTarget(localFile, Options{modifiedAt, {}});
    ensureFolder(folder);
    for (int attempt = 1;; ++attempt) {
        // A taken name that holds this very file (size and checksum) is this upload from an earlier attempt whose
        // answer got lost: done, not uploaded again as "name (2)".
        std::optional<UploadedFile> mine;
        target.path = freePath(fileName, folder, target, &mine);
        if (mine)
            return *mine;
        try {
            return transfer(localFile, target, progress);
        } catch (const NetworkError &error) {
            // The name was taken after it was found free: nothing was overwritten. A file there with the checksum this
            // upload sent is this upload (its answer got lost); anything else gets the next free name.
            if (error.kind() != NetworkError::Kind::PreconditionFailed || attempt >= maxNameAttempts)
                throw;
            if (!target.digest.isEmpty()) {
                if (auto existing = existingFile(target.path, target.size, target.digest))
                    return *existing;
            }
        }
    }
}

UploadedFile Uploader::uploadTo(const QString &localFile, const QString &path, const Options &options,
                                const Progress &progress) const
{
    Target target = makeTarget(localFile, options);
    target.path = path;
    try {
        return transfer(localFile, target, progress);
    } catch (const NetworkError &error) {
        // 412: a file took the name. One with the checksum this upload sent is this upload whose answer got lost;
        // anything else — a file of the same size included — is the caller's to decide (nothing was overwritten).
        if (error.kind() == NetworkError::Kind::PreconditionFailed && !target.digest.isEmpty()) {
            if (auto existing = existingFile(path, target.size, target.digest))
                return *existing;
        }
        throw;
    }
}

void Uploader::ensureFolder(const QString &folder) const
{
    if (folder.isEmpty() || folder == u"/")
        return;
    try {
        m_dav.propfind(m_dav.connection().filesUrl(folder), 0, {p::resourceType});
    } catch (const NetworkError &error) {
        if (error.kind() != NetworkError::Kind::NotFound)
            throw;
        m_dav.mkcolRecursive(folder);
    }
}

QString Uploader::freePath(const QString &fileName, const QString &folder, const Target &target,
                           std::optional<UploadedFile> *mine) const
{
    for (int number = 1; number <= 1000; ++number) {
        const QString path = joinPath(folder, numberedName(fileName, number));
        auto existing = stat(path);
        if (!existing)
            return path;
        // Only by content: a file of the same size alone is another file.
        if (mine && !target.digest.isEmpty() && existing->size == target.size && existing->fileId > 0 &&
            existing->hasSha256(target.digest)) {
            existing->alreadyThere = true;
            *mine = std::move(existing);
            return path;
        }
    }
    throw NetworkError(NetworkError::Kind::Conflict, QCoreApplication::translate("Uploader", "No free file name was found."), 409);
}

Response Uploader::putWhole(const QString &localFile, const Target &target, const Progress &progress) const
{
    QFile file(localFile);
    if (!file.open(QIODevice::ReadOnly))
        throw NetworkError(NetworkError::Kind::LocalFile, file.errorString());
    Request request;
    request.method = "PUT";
    request.url = m_dav.connection().filesUrl(target.path);
    request.headers = target.headers;
    // Refused (412) instead of overwriting when a file with this name appeared after it was found free.
    request.header("If-None-Match", "*");
    request.header("Content-Type", "application/octet-stream");
    request.header("Content-Length", QByteArray::number(target.size));
    request.bodyDevice = &file;
    request.timeoutMs = timeoutMs;
    const qint64 total = target.size;
    return send(request, [&progress, total](qint64 sent) {
        if (progress)
            progress(std::min(sent, total), total);
    });
}

Response Uploader::putChunked(const QString &localFile, const Target &target, const QString &fingerprint,
                              const Progress &progress) const
{
    const qint64 size = target.size;
    const qint64 chunk = effectiveChunkSize(size, chunkSize);
    const int count = chunkCount(size, chunk);
    const QString name = uploadFolderName(target.path, size, chunk, fingerprint);
    const QUrl folder = uploadFolderUrl(name);
    const Headers common{{"Destination", m_dav.connection().filesUrl(target.path).toEncoded()},
                         {"OC-Total-Length", QByteArray::number(size)}};

    for (bool restarted = false;; restarted = true) {
        // The upload folder, or the chunks an earlier attempt left in it (405: it exists).
        QMap<int, qint64> existing;
        Request mkcol;
        mkcol.method = "MKCOL";
        mkcol.url = folder;
        mkcol.headers = m_dav.connection().standardHeaders() + common;
        const Response made = m_dav.send(mkcol);
        if (made.status == 405)
            existing = existingChunks(folder);
        else
            HttpClient::throwIfError(made);

        auto length = [&](int index) { return index < count ? chunk : size - qint64(count - 1) * chunk; };
        int index = 1;
        while (index <= count && existing.value(index, -1) == length(index))
            ++index;

        QFile file(localFile);
        if (!file.open(QIODevice::ReadOnly))
            throw NetworkError(NetworkError::Kind::LocalFile, file.errorString());
        qint64 done = qint64(index - 1) * chunk;
        if (!file.seek(done))
            throw NetworkError(NetworkError::Kind::LocalFile, file.errorString());
        if (progress && done > 0)
            progress(done, size);
        try {
            for (; index <= count; ++index) {
                if (m_cancel && m_cancel->isCancelled())
                    throw NetworkError(NetworkError::Kind::Cancelled);
                const qint64 expected = length(index);
                QByteArray bytes = file.read(expected);
                if (bytes.size() != expected)
                    throw NetworkError(
                        NetworkError::Kind::LocalFile,
                        QCoreApplication::translate("Uploader", "The file changed while it was uploaded."));
                QBuffer body(&bytes);
                body.open(QIODevice::ReadOnly);
                Request put;
                put.method = "PUT";
                put.url = uploadFolderUrl(name + u'/' + QString::number(index));
                put.headers = common;
                put.header("Content-Type", "application/octet-stream");
                put.header("Content-Length", QByteArray::number(expected));
                put.bodyDevice = &body;
                put.timeoutMs = timeoutMs;
                // One retry of a chunk after a transient failure; the next attempt of the upload continues from here.
                for (int tries = 1;; ++tries) {
                    try {
                        body.seek(0);
                        const Response response = send(put, [&progress, done, size](qint64 sent) {
                            if (progress)
                                progress(std::min(done + sent, size), size);
                        });
                        HttpClient::throwIfError(response);
                        break;
                    } catch (const NetworkError &error) {
                        if (tries >= 2 || !error.isTransient())
                            throw;
                    }
                }
                done += expected;
                if (progress)
                    progress(done, size);
            }
            Headers moveHeaders = target.headers + common;
            moveHeaders.append(std::pair<QByteArray, QByteArray>("Overwrite", "F"));
            return assemble(name, target, moveHeaders);
        } catch (const NetworkError &error) {
            // The server expired the upload folder in the middle: once more from the start.
            if (error.kind() == NetworkError::Kind::NotFound && !restarted)
                continue;
            // Cancelled by the user, or given up for good (not a lost connection or a login problem): the chunks are of
            // no use any more. After a transient failure they stay, and the next attempt continues them; so do they
            // when the local file could not be read (it may be readable again).
            if (!error.isTransient() && error.kind() != NetworkError::Kind::Unauthorized &&
                error.kind() != NetworkError::Kind::LocalFile)
                abandonChunks(name);
            throw;
        }
    }
}

Response Uploader::assemble(const QString &name, const Target &target, const Headers &headers) const
{
    Request move;
    move.method = "MOVE";
    move.url = uploadFolderUrl(name + u"/.file"_s);
    move.headers = m_dav.connection().standardHeaders() + headers;
    move.timeoutMs = 30 * 60'000; // the server puts large files together before it answers
    Response done;
    done.status = 201;
    Response response;
    try {
        response = HttpClient::forCurrentThread().send(move, m_cancel);
    } catch (const NetworkError &error) {
        // The server may have put the file together although its answer got lost; a second MOVE would fail. Only taken
        // as done when the file there has this upload's checksum (when one was sent).
        if (error.kind() != NetworkError::Kind::Cancelled && existingFile(target.path, target.size, target.digest))
            return done;
        throw;
    }
    if (response.isSuccess())
        return response;
    if ((response.status == 404 || response.status >= 500) && existingFile(target.path, target.size, target.digest))
        return done;
    // 412: another file took the name meanwhile; this upload starts again under the next free name.
    if (response.status == 412)
        abandonChunks(name);
    HttpClient::throwIfError(response);
    return response;
}

void Uploader::abandonChunks(const QString &uploadFolderName) const
{
    if (uploadFolderName.isEmpty())
        return;
    // Without the cancel token: a cancelled upload still removes its chunks.
    try {
        DavClient(m_dav.connection()).remove(uploadFolderUrl(uploadFolderName));
    } catch (const NetworkError &error) {
        qCDebug(lcUpload) << "could not remove an upload folder:" << error.description();
    }
}

QMap<int, qint64> Uploader::existingChunks(const QUrl &folder) const
{
    QMap<int, qint64> chunks;
    for (const auto &resource : m_dav.propfind(folder, 1, {p::contentLength, p::size})) {
        bool ok = false;
        const int number = resource.lastPathComponent().toInt(&ok);
        if (!ok || number <= 0)
            continue;
        chunks.insert(number, resource.toInt64(p::contentLength).value_or(resource.toInt64(p::size).value_or(-1)));
    }
    return chunks;
}

std::optional<UploadedFile> Uploader::stat(const QString &path) const
{
    try {
        const auto found = m_dav.propfind(m_dav.connection().filesUrl(path), 0,
                                          {p::fileId, p::size, p::contentLength, p::etag, checksumsProperty()});
        if (found.empty())
            return std::nullopt;
        const auto &resource = found.front();
        UploadedFile file;
        file.path = path;
        file.fileId = resource.toInt64(p::fileId).value_or(0);
        file.size = resource.toInt64(p::size).value_or(resource.toInt64(p::contentLength).value_or(-1));
        file.etag = resource.string(p::etag).value_or(QString());
        file.etag.remove(u'"');
        file.checksums = parseChecksums(resource.node(checksumsProperty()));
        return file;
    } catch (const NetworkError &error) {
        if (error.kind() == NetworkError::Kind::NotFound)
            return std::nullopt;
        throw;
    }
}

std::optional<UploadedFile> Uploader::existingFile(const QString &path, qint64 size, const QString &sha256) const
{
    try {
        auto file = stat(path);
        if (!file || file->size != size || file->fileId <= 0)
            return std::nullopt;
        if (!sha256.isEmpty() && !file->hasSha256(sha256))
            return std::nullopt;
        file->alreadyThere = true;
        return file;
    } catch (const NetworkError &) {
        return std::nullopt;
    }
}

UploadedFile Uploader::finish(const QString &path, const Response &response) const
{
    HttpClient::throwIfError(response);
    QString etag = QString::fromLatin1(response.header("oc-etag").isEmpty() ? response.header("etag") : response.header("oc-etag"));
    etag.remove(u'"');
    if (const auto id = parseFileId(response.header("oc-fileid")))
        return UploadedFile{*id, path, etag};
    // Some servers (or a MOVE through a proxy) leave the header out: ask.
    const auto found = stat(path);
    if (!found || found->fileId <= 0)
        throw NetworkError(NetworkError::Kind::InvalidResponse, u"upload without file id"_s);
    UploadedFile file = *found;
    file.alreadyThere = false;
    return file;
}

Response Uploader::send(Request request, const std::function<void(qint64)> &sent) const
{
    if (m_cancel && m_cancel->isCancelled())
        throw NetworkError(NetworkError::Kind::Cancelled);
    request.headers = m_dav.connection().standardHeaders() + request.headers;
    // media-finish: the upload bandwidth limit (SPEC §7.17.2) for manual uploads and the backup alike; a limit changed
    // in the middle applies at once (the limiter is asked for every piece).
    std::unique_ptr<ThrottledDevice> throttled;
    if (request.bodyDevice) {
        throttled = std::make_unique<ThrottledDevice>(request.bodyDevice, Bandwidth::upload(), m_cancel);
        const qint64 start = request.bodyDevice->pos();
        throttled->open(QIODevice::ReadOnly);
        throttled->seek(start);
        request.bodyDevice = throttled.get();
    }
    std::unique_ptr<QNetworkReply> reply(HttpClient::forCurrentThread().start(request));
    QByteArray data;
    QEventLoop loop;
    QObject::connect(reply.get(), &QNetworkReply::readyRead, &loop, [&] { data += reply->readAll(); });
    QObject::connect(reply.get(), &QNetworkReply::uploadProgress, &loop, [&sent](qint64 bytes, qint64) {
        if (sent)
            sent(bytes);
    });
    QObject::connect(reply.get(), &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QTimer poll;
    if (m_cancel) {
        QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
            if (m_cancel->isCancelled())
                reply->abort();
        });
        poll.start(100);
    }
    // The same watchdog as HttpClient::sendOnce: Qt's transfer timeout has been seen not to fire when a tunnel died
    // mid-request. Nothing sent and nothing received for the timeout plus 15 s ends the request, so the caller's thread
    // does not wait in this loop for ever.
    bool stalled = false;
    QTimer watchdog;
    watchdog.setSingleShot(true);
    if (request.timeoutMs > 0) {
        watchdog.setInterval(request.timeoutMs + stallGraceMs);
        const auto alive = [&watchdog] { watchdog.start(); };
        QObject::connect(reply.get(), &QNetworkReply::readyRead, &watchdog, alive);
        QObject::connect(reply.get(), &QNetworkReply::uploadProgress, &watchdog, alive);
        QObject::connect(&watchdog, &QTimer::timeout, &loop, [&] {
            stalled = true;
            reply->abort();
            loop.quit();
        });
        watchdog.start();
    }
    if (!reply->isFinished())
        loop.exec();
    watchdog.stop();
    if (reply->isOpen()) // closed after an abort
        data += reply->readAll();
    if (m_cancel && m_cancel->isCancelled())
        throw NetworkError(NetworkError::Kind::Cancelled);
    if (stalled)
        throw NetworkError(NetworkError::Kind::TimedOut);
    if (auto error = HttpClient::transportError(reply.get()))
        throw *error;
    Response response = HttpClient::responseFrom(reply.get());
    response.data = std::move(data);
    return response;
}

} // namespace ncp::net
