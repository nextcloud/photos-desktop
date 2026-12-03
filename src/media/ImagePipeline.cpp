// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ImagePipeline.h"
#include "Decoders.h"
#include "PreviewStorage.h"
#include "VideoPoster.h"
#include "CacheMemoryPressure.h"
#include "domain/CacheImportance.h"
#include "domain/TileDecode.h"
#include "store/CacheImportanceStore.h"
#include "net/PhotosApi.h"
#include "store/AccountStore.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QNetworkInformation>
#include <QNetworkReply>
#include <QSaveFile>
#include <QSettings>
#include <QStorageInfo>
#include <QThreadStorage>
#include <QThreadPool>
#include <QTimer>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>

Q_LOGGING_CATEGORY(lcMedia, "ncp.media")

using namespace Qt::StringLiterals;

namespace ncp::media {

QString ImageKey::cacheKey() const
{
    return QString::number(fileId) + u'/' + etag + u'/' + QString::number(bucket) +
           (publicToken.isEmpty() ? QString() : u'/' + publicToken) + (edit.isEmpty() ? QString() : u"/e:"_s + edit) +
           (side > 0 ? (fill ? u"/s"_s : u"/f"_s) + QString::number(side) : QString()) + // memory-perf
           (box.width() > 0 && box.height() > 0 ? u"/b"_s + QString::number(box.width()) + u'x' + QString::number(box.height())
                                                 : QString());
}

namespace CachePaths {
static QString etagHash(const QString &etag)
{
    return QString::fromLatin1(QCryptographicHash::hash(etag.toUtf8(), QCryptographicHash::Md5).toHex().left(10));
}

QString preview(const QString &root, const ImageKey &key)
{
    const auto shard = QStringLiteral("%1").arg(quint64(key.fileId) % 256, 2, 16, QLatin1Char('0'));
    return root + u"/previews/"_s + QString::number(key.bucket) + u'/' + shard + u'/' + QString::number(key.fileId) +
           u'-' + etagHash(key.etag) + u".img"_s;
}

QString original(const QString &root, FileId fileId, const QString &etag, const QString &name)
{
    // The suffix comes from the server's file name: letters and digits only, so the cache name stays one plain file
    // name.
    auto suffix = QFileInfo(name).suffix().toLower();
    if (suffix.size() > 10 ||
        std::any_of(suffix.cbegin(), suffix.cend(), [](QChar c) { return !c.isLetterOrNumber() || c.unicode() > 127; }))
        suffix.clear();
    return root + u"/originals/"_s + QString::number(fileId) + u'-' + etagHash(etag) +
           (suffix.isEmpty() ? QString() : u'.' + suffix);
}
} // namespace CachePaths

/// Runs in the pipeline's thread: queue, network, disk.
class PipelineWorker : public QObject
{
    Q_OBJECT
public:
    PipelineWorker(ImagePipeline *pipeline, QString directory, net::ServerConnection connection)
        : m_pipeline(pipeline)
        , m_directory(std::move(directory))
        , m_connection(std::move(connection))
        , m_api(m_connection)
    {
    }

    void request(const ImageKey &key, int priority)
    {
        const auto cacheKey = key.cacheKey();
        if (m_inflight.contains(cacheKey))
            return;
        // Move to the front: the newest request is the one on screen.
        auto it = std::find_if(m_queue.begin(), m_queue.end(), [&](const Pending &p) { return p.key.cacheKey() == cacheKey; });
        if (it != m_queue.end())
            m_queue.erase(it);
        m_queue.push_front({key, priority, ++m_sequence});
        pump();
    }

    void cancel(const QString &cacheKey)
    {
        auto it = std::find_if(m_queue.begin(), m_queue.end(), [&](const Pending &p) { return p.key.cacheKey() == cacheKey; });
        if (it != m_queue.end())
            m_queue.erase(it);
        if (auto reply = m_inflight.value(cacheKey)) {
            // Keep large previews that are nearly done; drop small ones.
            reply->abort();
        }
        // media-finish: a poster nobody waits for any more stops reading.
        if (const auto token = m_posterCancels.value(cacheKey))
            token->cancel();
    }

    void retain(const QSet<QString> &keep)
    {
        std::erase_if(m_queue, [&](const Pending &p) { return !keep.contains(p.key.cacheKey()) && p.priority <= 0; });
    }

    void fetchOriginal(const MediaItem &item)
    {
        const QString target = CachePaths::original(m_directory, item.fileId, item.etag, item.name);
        if (QFileInfo::exists(target)) {
            touch(target);
            Q_EMIT m_pipeline->originalReady(item.fileId, target);
            return;
        }
        net::Request request;
        request.url = m_connection.originalUrl(item.path);
        request.headers = m_connection.standardHeaders();
        request.timeoutMs = 120'000;
        auto *reply = net::HttpClient::forCurrentThread().start(request);
        auto file = std::make_shared<QSaveFile>(target);
        QDir().mkpath(QFileInfo(target).absolutePath());
        if (!file->open(QIODevice::WriteOnly)) {
            reply->abort();
            reply->deleteLater();
            Q_EMIT m_pipeline->originalFailed(item.fileId, file->errorString());
            return;
        }
        const FileId fileId = item.fileId;
        connect(reply, &QNetworkReply::readyRead, this, [reply, file] { file->write(reply->readAll()); });
        connect(reply, &QNetworkReply::downloadProgress, this,
                [this, fileId](qint64 received, qint64 total) { Q_EMIT m_pipeline->originalProgress(fileId, received, total); });
        connect(reply, &QNetworkReply::finished, this, [this, reply, file, target, fileId] {
            reply->deleteLater();
            file->write(reply->readAll());
            const auto response = net::HttpClient::responseFrom(reply);
            if (const auto error = net::HttpClient::transportError(reply)) {
                file->cancelWriting();
                Q_EMIT m_pipeline->originalFailed(fileId, error->description());
                return;
            }
            if (!response.isSuccess()) {
                file->cancelWriting();
                Q_EMIT m_pipeline->originalFailed(
                    fileId, net::NetworkError::fromStatus(response.status, {}).value_or(net::NetworkError(net::NetworkError::Kind::Http)).description());
                return;
            }
            file->commit();
            Q_EMIT m_pipeline->originalReady(fileId, target);
            trimOriginalsSoon();
        });
    }

    void trim()
    {
        trimPreviews(m_directory + u"/previews"_s, m_diskLimit);
        trimDirectory(m_directory + u"/originals"_s, qint64(1) << 30);
    }

    /// d8-quality: previews by importance and age within per-size pools (Apple §18.2.3, `CacheEviction::plan`).
    void trimPreviews(const QString &root, qint64 limit)
    {
        QElapsedTimer timer;
        timer.start();
        QHash<FileId, quint8> tiers;
        if (const auto provider = m_pipeline ? m_pipeline->importanceProvider() : nullptr) {
            try {
                tiers = provider();
            } catch (const std::exception &error) {
                qCWarning(lcMedia) << "cache importance:" << error.what();
            }
        }
        std::vector<domain::CacheEviction::File> files;
        QStringList paths;
        QDirIterator it(root, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            it.next();
            const QFileInfo info = it.fileInfo();
            // previews/<bucket>/<shard>/<fileId>-<etag hash>.img
            const int bucket = info.dir().absolutePath().section(u'/', -2, -2).toInt();
            const FileId fileId = info.fileName().section(u'-', 0, 0).toLongLong();
            files.push_back({info.size(), info.lastModified().toSecsSinceEpoch(), domain::cachePoolForBucket(bucket),
                             tiers.value(fileId), false, false});
            paths.append(info.filePath());
        }
        const auto plan = domain::CacheEviction::plan(files, domain::CachePoolBudgets(limit));
        for (const int index : plan.removals)
            QFile::remove(paths.at(index));
        qCInfo(lcMedia).nospace() << "preview cache: " << files.size() << " files, " << plan.removals.size() << " removed, "
                                  << plan.remaining / (1024 * 1024) << " MB of " << limit / (1024 * 1024) << " MB, "
                                  << tiers.size() << " important photos, " << timer.elapsed() << " ms";
        if (m_pipeline) {
            QHash<FileId, quint8> important;
            for (auto i = tiers.cbegin(); i != tiers.cend(); ++i)
                if (i.value() >= 3)
                    important.insert(i.key(), i.value());
            m_pipeline->setLastTiers(std::move(important));
        }
    }

    qint64 m_diskLimit = qint64(4) << 30;

private:
    struct Pending
    {
        ImageKey key;
        int priority;
        quint64 sequence;
    };

    static void writeFile(const QString &path, const QByteArray &bytes)
    {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QSaveFile file(path);
        if (file.open(QIODevice::WriteOnly)) {
            file.write(bytes);
            file.commit();
        }
    }

    static void touch(const QString &path)
    {
        QFile file(path);
        if (file.open(QIODevice::ReadWrite))
            file.setFileTime(QDateTime::currentDateTime(), QFileDevice::FileModificationTime);
    }

    void trimOriginalsSoon()
    {
        if (!m_trimTimer) {
            m_trimTimer = new QTimer(this);
            m_trimTimer->setSingleShot(true);
            connect(m_trimTimer, &QTimer::timeout, this, &PipelineWorker::trim);
        }
        m_trimTimer->start(30'000);
    }

    static void trimDirectory(const QString &root, qint64 limit)
    {
        struct Entry
        {
            QString path;
            qint64 size;
            QDateTime used;
        };
        std::vector<Entry> entries;
        qint64 total = 0;
        QDirIterator it(root, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            it.next();
            const auto info = it.fileInfo();
            entries.push_back({info.filePath(), info.size(), info.lastModified()});
            total += info.size();
        }
        if (total <= limit)
            return;
        std::sort(entries.begin(), entries.end(), [](const Entry &a, const Entry &b) { return a.used < b.used; });
        // Down to 90 % of the limit, least recently used first.
        for (const auto &entry : entries) {
            if (total <= limit * 9 / 10)
                break;
            if (QFile::remove(entry.path))
                total -= entry.size;
        }
    }

    void pump()
    {
        constexpr int maxConcurrent = 8;
        while (m_running < maxConcurrent && !m_queue.empty()) {
            // Highest priority first; among equals the newest (front).
            auto best = m_queue.begin();
            for (auto it = m_queue.begin(); it != m_queue.end(); ++it) {
                if (it->priority > best->priority)
                    best = it;
            }
            const ImageKey key = best->key;
            m_queue.erase(best);
            start(key);
        }
    }

    /// Decodes on the pool and delivers. With `serverData`, first stores those bytes at `path` (as WebP, SPEC §5.5).
    void decodeAndDeliver(const ImageKey &key, const QString &path, int maxPixels, bool fromOriginal,
                          const QByteArray &serverData = {})
    {
        ++m_running;
        QPointer<ImagePipeline> pipeline = m_pipeline;
        const QString root = m_directory;
        // Edit renditions (D5): an edited key is delivered edited.
        const auto hook = key.edit.isEmpty() || !m_pipeline ? nullptr : m_pipeline->renditionHook();
        m_decodePool.start([this, pipeline, key, path, maxPixels, fromOriginal, root, hook, serverData] {
#ifndef NDEBUG
            // Debug builds: NCP_DEBUG_PREVIEW_DELAY_MS slows previews down to look at the loading state (BlurHash).
            static const int debugDelay = qEnvironmentVariableIntValue("NCP_DEBUG_PREVIEW_DELAY_MS");
            if (debugDelay > 0 && !serverData.isEmpty())
                QThread::msleep(debugDelay);
#endif
            if (!serverData.isEmpty())
                writeFile(path, PreviewStorage::encodeForDisk(serverData));
            QImage image = hook ? hook->cachedRendition(key) : QImage();
            const bool rendered = !image.isNull();
            if (!rendered && !hook && !fromOriginal) {
                // memory-perf: straight to the tile's size (JPEG scales while decoding).
                image = decodeFileForTile(path, maxPixels, TileTarget{key.side, key.fill, key.box});
            } else {
                if (!rendered)
                    image = decodeFile(path, maxPixels, fromOriginal ? key.mimeType : QString());
                if (!rendered && !image.isNull() && fromOriginal) {
                    // Keep the locally made thumbnail like a server preview.
                    writeFile(CachePaths::preview(root, key), PreviewStorage::encodeImage(image));
                }
                if (!rendered && hook && !image.isNull())
                    image = hook->render(key, image);
                // Renditions and local thumbnails are kept at the bucket's size; the tile gets its own.
                image = scaleForTile(std::move(image), maxPixels, TileTarget{key.side, key.fill, key.box});
            }
            if (!fromOriginal && serverData.isEmpty())
                touch(path);
            QMetaObject::invokeMethod(this, [this, pipeline, key, image] {
                --m_running;
                if (pipeline) {
                    if (image.isNull())
                        Q_EMIT pipeline->failed(key.cacheKey(), key.fileId, tr("The picture could not be read."));
                    else
                        pipeline->insert(key, image);
                }
                pump();
            });
        });
    }

    void start(const ImageKey &key)
    {
        // capture: a local photo that is not backed up yet (negative id, the local file as path; SPEC §7.17.5). Decoded
        // from the file, kept in memory only; the file itself is never written or touched.
        if (key.fileId < 0 && !key.path.isEmpty()) {
            ++m_running;
            QPointer<ImagePipeline> pipeline = m_pipeline;
            m_decodePool.start([this, pipeline, key] {
                const QImage image = decodeFileForTile(key.path, key.bucket, TileTarget{key.side, key.fill, key.box});
                QMetaObject::invokeMethod(this, [this, pipeline, key, image] {
                    --m_running;
                    if (pipeline) {
                        if (image.isNull())
                            Q_EMIT pipeline->failed(key.cacheKey(), key.fileId, tr("The picture could not be read."));
                        else
                            pipeline->insert(key, image);
                    }
                    pump();
                });
            });
            return;
        }
        const QString path = CachePaths::preview(m_directory, key);
        if (QFileInfo::exists(path)) {
            decodeAndDeliver(key, path, key.bucket, false);
            return;
        }
        // memory-perf: a preview smart offline keeps, before the server (or the original) is asked.
        if (key.publicToken.isEmpty() && m_pipeline) {
            if (const auto resolver = m_pipeline->keptPreviewResolver()) {
                const QString kept = resolver(key.fileId, key.etag, key.bucket);
                if (!kept.isEmpty() && QFileInfo::exists(kept)) {
                    decodeAndDeliver(key, kept, key.bucket, false);
                    return;
                }
            }
        }
        if (!key.hasPreview && key.publicToken.isEmpty()) {
            startOriginal(key);
            return;
        }
        net::Request request;
        if (!key.publicToken.isEmpty()) {
            request.url = m_api.publicPreviewUrl(key.fileId, key.bucket, key.publicToken);
            request.header("User-Agent", net::userAgent().toUtf8());
        } else {
            request.url = m_api.previewUrl(key.fileId, key.bucket, key.etag);
            request.headers = m_connection.standardHeaders();
        }
        request.header("Accept", "image/*");
        request.timeoutMs = 60'000;
        auto *reply = net::HttpClient::forCurrentThread().start(request);
        const QString cacheKey = key.cacheKey();
        m_inflight.insert(cacheKey, reply);
        ++m_running;
        connect(reply, &QNetworkReply::finished, this, [this, reply, key, cacheKey, path] {
            m_inflight.remove(cacheKey);
            --m_running;
            reply->deleteLater();
            const auto data = reply->readAll();
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (reply->error() == QNetworkReply::OperationCanceledError) {
                pump();
                return;
            }
            if (status >= 200 && status < 300 && !data.isEmpty()) {
                decodeAndDeliver(key, path, key.bucket, false, data);
                // d8-quality: trim after every 2000 downloads (Apple §18.2.3), besides at start and every half hour.
                if (++m_downloadsSinceTrim >= 2000) {
                    m_downloadsSinceTrim = 0;
                    QTimer::singleShot(5000, this, &PipelineWorker::trim);
                }
            } else if ((status == 404 || status == 415 || status == 500) && key.publicToken.isEmpty()) {
                // No preview on the server (e.g. HEIC without a provider): make one from the original.
                startOriginal(key);
            } else if (m_pipeline) {
                const auto error = net::HttpClient::transportError(reply);
                Q_EMIT m_pipeline->failed(cacheKey, key.fileId,
                                          error ? error->description() : tr("The preview could not be loaded (%1).").arg(status));
            }
            pump();
        });
    }

    void startOriginal(ImageKey key)
    {
        // testdata: grids and the viewer name only the file id of the user's own files; the path comes from the index.
        if (key.path.isEmpty() && key.fileId > 0 && m_pipeline) {
            if (const auto resolve = m_pipeline->pathResolver())
                key.path = resolve(key.fileId);
        }
        // media-finish: a video without a server preview gets a poster frame made here.
        if (key.mimeType.startsWith(u"video/") && key.fileId > 0) {
            startPoster(key);
            return;
        }
        if (key.path.isEmpty() || key.mimeType.startsWith(u"video/")) {
            if (m_pipeline)
                Q_EMIT m_pipeline->failed(key.cacheKey(), key.fileId, tr("No preview."));
            pump();
            return;
        }
        const QString target = CachePaths::original(m_directory, key.fileId, key.etag, key.path);
        if (QFileInfo::exists(target)) {
            decodeAndDeliver(key, target, key.bucket, true);
            return;
        }
        net::Request request;
        request.url = m_connection.originalUrl(key.path);
        request.headers = m_connection.standardHeaders();
        request.timeoutMs = 120'000;
        auto *reply = net::HttpClient::forCurrentThread().start(request);
        const QString cacheKey = key.cacheKey();
        m_inflight.insert(cacheKey, reply);
        ++m_running;
        // Originals larger than 50 MB are not downloaded for a thumbnail: by the announced length, and (no
        // Content-Length, chunked) by what has come. A small read buffer makes the network thread wait for us (else
        // it reads on into memory however much the server sends).
        reply->setReadBufferSize(qint64(1) << 20);
        auto received = std::make_shared<QByteArray>();
        connect(reply, &QNetworkReply::metaDataChanged, this, [reply] {
            if (reply->header(QNetworkRequest::ContentLengthHeader).toLongLong() > maxThumbnailOriginalBytes)
                reply->abort();
        });
        connect(reply, &QNetworkReply::readyRead, this, [reply, received] {
            *received += reply->readAll();
            if (received->size() > maxThumbnailOriginalBytes)
                reply->abort();
        });
        connect(reply, &QNetworkReply::finished, this, [this, reply, key, cacheKey, target, received] {
            m_inflight.remove(cacheKey);
            --m_running;
            reply->deleteLater();
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            // An aborted download (too large, cancelled) is not a picture: its first part is never stored.
            QByteArray data;
            if (reply->error() == QNetworkReply::NoError)
                data = *received + reply->readAll();
            received->clear();
            if (status >= 200 && status < 300 && !data.isEmpty() && data.size() <= maxThumbnailOriginalBytes) {
                QDir().mkpath(QFileInfo(target).absolutePath());
                QSaveFile file(target);
                if (file.open(QIODevice::WriteOnly)) {
                    file.write(data);
                    file.commit();
                }
                decodeAndDeliver(key, target, key.bucket, true);
            } else if (m_pipeline) {
                Q_EMIT m_pipeline->failed(cacheKey, key.fileId, tr("No preview."));
            }
            pump();
        });
    }

    /// media-finish: a poster frame (SPEC §5.5, Apple §20.1) from a local copy, else from byte ranges of the original
    /// (at most `VideoPoster::maxRemoteBytes`), stored like a server preview under every bucket up to its size.
    void startPoster(const ImageKey &key)
    {
        const QString cacheKey = key.cacheKey();
        const QString memo = QString::number(key.fileId) + u'/' + key.etag;
        if (m_posterUnreadable.contains(memo) || m_posterCancels.contains(cacheKey) || !m_pipeline) {
            if (m_pipeline && !m_posterCancels.contains(cacheKey))
                Q_EMIT m_pipeline->failed(cacheKey, key.fileId, tr("No preview."));
            pump();
            return;
        }
        QString local = m_pipeline->cachedOriginal(key.fileId, key.etag);
        if (local.isEmpty()) {
            if (const auto resolve = m_pipeline->localCopyResolver())
                local = resolve(key.fileId, key.etag);
        }
        if (local.isEmpty() && (key.path.isEmpty() || m_pipeline->isConstrained())) {
            Q_EMIT m_pipeline->failed(cacheKey, key.fileId, tr("No preview."));
            pump();
            return;
        }
        auto cancel = std::make_shared<net::CancelToken>();
        m_posterCancels.insert(cacheKey, cancel);
        net::Request request;
        if (local.isEmpty()) {
            request.url = m_connection.originalUrl(key.path);
            request.headers = m_connection.standardHeaders();
        }
        QPointer<ImagePipeline> pipeline = m_pipeline;
        const QString root = m_directory;
        m_posterPool.start([this, pipeline, key, cacheKey, memo, local, request, cancel, root] {
            const int size = VideoPoster::renderBucket(key.bucket);
            VideoPoster::Result result;
            if (!local.isEmpty()) {
                result = VideoPoster::fromFile(local, size, cancel);
            } else {
                VideoPoster::RangeReader reader(request, -1, VideoPoster::maxRemoteBytes, cancel);
                result = VideoPoster::fromRemote(reader, key.path, size);
            }
            QImage delivered;
            if (!result.image.isNull()) {
                const int renderedAt = std::max(result.image.width(), result.image.height());
                for (const int bucket : VideoPoster::storedBuckets(renderedAt, key.bucket)) {
                    ImageKey stored = key;
                    stored.bucket = bucket;
                    const QImage scaled = bucket >= renderedAt ? result.image
                                                               : result.image.scaled(bucket, bucket, Qt::KeepAspectRatio, Qt::SmoothTransformation);
                    writeFile(CachePaths::preview(root, stored), PreviewStorage::encodeImage(scaled));
                    if (bucket == key.bucket)
                        delivered = scaleForTile(scaled, key.bucket, TileTarget{key.side, key.fill, key.box}); // memory-perf
                }
            }
            qCDebug(lcMedia) << "poster" << key.fileId << (local.isEmpty() ? "remote" : "local") << "bytes" << result.bytesRead
                             << (delivered.isNull() ? result.detail : u"ok"_s);
            QMetaObject::invokeMethod(this, [this, pipeline, key, cacheKey, memo, delivered, result] {
                m_posterCancels.remove(cacheKey);
                if (result.failure == VideoPoster::Failure::Unreadable)
                    m_posterUnreadable.insert(memo);
                if (pipeline) {
                    if (delivered.isNull())
                        Q_EMIT pipeline->failed(cacheKey, key.fileId, tr("No preview."));
                    else
                        pipeline->insert(key, delivered);
                }
                pump();
            });
        });
        pump();
    }

    QPointer<ImagePipeline> m_pipeline;
    QString m_directory;
    net::ServerConnection m_connection;
    net::PhotosApi m_api;
    std::deque<Pending> m_queue;
    QHash<QString, QPointer<QNetworkReply>> m_inflight;
    quint64 m_sequence = 0;
    int m_running = 0;
    int m_downloadsSinceTrim = 0;
    QTimer *m_trimTimer = nullptr;
    // media-finish: posters run on their own two threads (a frame can take seconds; previews must not wait for it).
    QThreadPool m_posterPool;
    // Decodes run on the worker's own pool: their tasks call back into the worker, so it waits for them before it goes
    // (the global pool would let them outlive it).
    QThreadPool m_decodePool;
    QHash<QString, net::CancelTokenPtr> m_posterCancels;
    QSet<QString> m_posterUnreadable;

public:
    ~PipelineWorker() override
    {
        for (const auto &token : std::as_const(m_posterCancels))
            token->cancel();
        // Decodes not started yet are dropped; running ones finish (their results go nowhere: the events they post
        // to this worker are discarded with it).
        m_decodePool.clear();
        m_posterPool.clear();
        m_decodePool.waitForDone();
        m_posterPool.waitForDone();
    }

    void initPosterPool()
    {
        m_posterPool.setMaxThreadCount(2);
        m_decodePool.setMaxThreadCount(std::max(2, QThread::idealThreadCount()));
        m_decodePool.setObjectName(u"ImageDecode"_s);
    }
};

ImagePipeline::ImagePipeline(QString cacheDirectory, net::ServerConnection connection, QObject *parent)
    : QObject(parent)
    , m_directory(std::move(cacheDirectory))
    , m_diskLimit(effectiveDiskLimit(m_directory))
{
    qRegisterMetaType<ImageKey>();
    qRegisterMetaType<MediaItem>();
    qRegisterMetaType<FileId>("ncp::FileId");
    // d8-quality: 192 MB of decoded previews (SPEC §10: < 600 MB resident while scrolling); was a QCache of 768 MB.
    // memory-perf: the decodes per file follow the memory cache (called with m_mutex held).
    m_memory.setRemovalHandler([this](const QString &key, qint64 fileId) {
        const auto found = m_variants.find(fileId);
        if (found == m_variants.end())
            return;
        found->removeIf([&key](const ImageKey &variant) { return variant.cacheKey() == key; });
        if (found->isEmpty())
            m_variants.erase(found);
    });
    m_worker = new PipelineWorker(this, m_directory, std::move(connection));
    m_worker->initPosterPool();
    // media-finish: no video byte ranges for posters on a metered connection.
    if (QNetworkInformation::loadBackendByFeatures(QNetworkInformation::Feature::Metered)) {
        auto *info = QNetworkInformation::instance();
        m_constrained = info->isMetered();
        connect(info, &QNetworkInformation::isMeteredChanged, this, [this](bool metered) { m_constrained = metered; });
    }
    m_worker->m_diskLimit = m_diskLimit;
    connect(CacheMemoryPressure::instance(), &CacheMemoryPressure::pressure, this, [this](int level) {
        const qint64 freed = relieveMemory(level);
        qCInfo(lcMedia) << "memory pressure" << level << "- gave back" << freed / (1024 * 1024) << "MB of decoded previews";
    });
    m_worker->moveToThread(&m_thread);
    connect(&m_thread, &QThread::finished, m_worker, &QObject::deleteLater);
    connect(this, &ImagePipeline::requestQueued, m_worker, &PipelineWorker::request);
    connect(this, &ImagePipeline::cancelQueued, m_worker, &PipelineWorker::cancel);
    connect(this, &ImagePipeline::retainQueued, m_worker, &PipelineWorker::retain);
    connect(this, &ImagePipeline::originalQueued, m_worker, &PipelineWorker::fetchOriginal);
    connect(this, &ImagePipeline::trimQueued, m_worker, &PipelineWorker::trim);
    m_thread.setObjectName(u"ImagePipeline"_s);
    m_thread.start();
    // Trim once shortly after start and every half hour.
    auto *timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, &ImagePipeline::trimQueued);
    timer->start(30 * 60 * 1000);
    QTimer::singleShot(60'000, this, &ImagePipeline::trimQueued);
}

ImagePipeline::~ImagePipeline()
{
    m_thread.quit();
    m_thread.wait();
}

const QImage *ImagePipeline::findLocked(const ImageKey &key, QString *usedKey) const
{
    const QString exact = key.cacheKey();
    if (const auto *image = m_memory.object(exact)) {
        if (usedKey)
            *usedKey = exact;
        return image;
    }
    if (key.side <= 0)
        return nullptr;
    // memory-perf: a larger decode of the same preview that is cheap to show (at most half as large again).
    for (const ImageKey &variant : m_variants.value(key.fileId)) {
        if (variant.bucket != key.bucket || variant.etag != key.etag || variant.edit != key.edit ||
            variant.publicToken != key.publicToken || variant.fill != key.fill || variant.box.isValid() ||
            !(variant.side <= 0 ? false : domain::TileDecode::reusable(variant.side, key.side)))
            continue;
        const QString found = variant.cacheKey();
        if (const auto *image = m_memory.object(found)) {
            if (usedKey)
                *usedKey = found;
            return image;
        }
    }
    return nullptr;
}

QImage ImagePipeline::cached(const ImageKey &key, QString *usedKey) const
{
    QMutexLocker lock(&m_mutex);
    if (const auto *image = findLocked(key, usedKey))
        return *image;
    return {};
}

QImage ImagePipeline::bestCached(FileId fileId, const QString &etag, int bucket) const
{
    const QString tag = renditionTag(fileId);
    QMutexLocker lock(&m_mutex);
    // memory-perf: any decode of the file (bucket and tile size) as a placeholder: the largest at or below the bucket,
    // else the smallest above it.
    const QImage *below = nullptr;
    const QImage *above = nullptr;
    const auto variants = m_variants.value(fileId);
    for (const ImageKey &variant : variants) {
        if (variant.etag != etag || variant.edit != tag || !variant.publicToken.isEmpty())
            continue;
        const auto *image = m_memory.object(variant.cacheKey());
        if (!image)
            continue;
        const auto longEdge = [](const QImage *i) { return std::max(i->width(), i->height()); };
        if (variant.bucket <= bucket) {
            if (!below || longEdge(image) > longEdge(below))
                below = image;
        } else if (!above || longEdge(image) < longEdge(above)) {
            above = image;
        }
    }
    const QImage *best = below ? below : above;
    return best ? *best : QImage();
}

void ImagePipeline::setLocalCopyResolver(LocalCopyResolver resolver)
{
    QMutexLocker lock(&m_mutex);
    m_localCopyResolver = std::move(resolver);
}

ImagePipeline::LocalCopyResolver ImagePipeline::localCopyResolver() const
{
    QMutexLocker lock(&m_mutex);
    return m_localCopyResolver;
}

void ImagePipeline::setKeptPreviewResolver(KeptPreviewResolver resolver)
{
    QMutexLocker lock(&m_mutex);
    m_keptPreviewResolver = std::move(resolver);
}

ImagePipeline::KeptPreviewResolver ImagePipeline::keptPreviewResolver() const
{
    QMutexLocker lock(&m_mutex);
    return m_keptPreviewResolver;
}

void ImagePipeline::setRenditionHook(std::shared_ptr<RenditionHook> hook)
{
    QMutexLocker lock(&m_mutex);
    m_renditionHook = std::move(hook);
}

void ImagePipeline::setPathResolver(PathResolver resolver)
{
    QMutexLocker lock(&m_mutex);
    m_pathResolver = std::move(resolver);
}

ImagePipeline::PathResolver ImagePipeline::pathResolver() const
{
    QMutexLocker lock(&m_mutex);
    return m_pathResolver;
}

ImagePipeline::PathResolver ImagePipeline::pathsFromIndex(const QString &databasePath)
{
    return [databasePath](FileId fileId) -> QString {
        static QThreadStorage<QHash<QString, std::shared_ptr<store::AccountStore>>> readers;
        auto &map = readers.localData();
        auto reader = map.value(databasePath);
        if (!reader) {
            reader = std::make_shared<store::AccountStore>(databasePath, store::Database::Mode::ReadOnly);
            map.insert(databasePath, reader);
        }
        const auto item = reader->item(fileId);
        return item ? item->path : QString();
    };
}

std::shared_ptr<RenditionHook> ImagePipeline::renditionHook() const
{
    QMutexLocker lock(&m_mutex);
    return m_renditionHook;
}

QString ImagePipeline::renditionTag(FileId fileId) const
{
    const auto hook = renditionHook();
    return hook ? hook->tag(fileId) : QString();
}

void ImagePipeline::renditionsChanged(const QList<FileId> &fileIds)
{
    for (const FileId fileId : fileIds)
        Q_EMIT loaded(QString(), fileId, 0);
}

void ImagePipeline::insert(const ImageKey &key, const QImage &image)
{
    {
        QMutexLocker lock(&m_mutex);
        m_memory.insert(key.cacheKey(), image, key.fileId);
        if (m_memory.contains(key.cacheKey()))
            m_variants[key.fileId].append(key); // memory-perf: removed again by the cache's removal handler
        m_requested.remove(key.cacheKey());
    }
    Q_EMIT loaded(key.cacheKey(), key.fileId, key.bucket);
}

void ImagePipeline::request(const ImageKey &key, int priority)
{
    {
        QMutexLocker lock(&m_mutex);
        if (findLocked(key, nullptr)) // memory-perf: also a reusable larger decode
            return;
        m_requested.insert(key.cacheKey());
    }
    Q_EMIT requestQueued(key, priority);
}

void ImagePipeline::cancel(const ImageKey &key)
{
    Q_EMIT cancelQueued(key.cacheKey());
}

void ImagePipeline::retainOnly(const QSet<QString> &keep)
{
    Q_EMIT retainQueued(keep);
}

QString ImagePipeline::cachedOriginal(FileId fileId, const QString &etag) const
{
    QDir dir(m_directory + u"/originals"_s);
    const QString prefix = QFileInfo(CachePaths::original(m_directory, fileId, etag, {})).fileName();
    const auto matches = dir.entryList({prefix + u'*'}, QDir::Files);
    return matches.isEmpty() ? QString() : dir.filePath(matches.first());
}

void ImagePipeline::fetchOriginal(const MediaItem &item)
{
    Q_EMIT originalQueued(item);
}

void ImagePipeline::setDiskLimit(qint64 bytes)
{
    m_diskLimit = bytes;
    QMetaObject::invokeMethod(m_worker, [worker = m_worker, bytes] { worker->m_diskLimit = bytes; });
}

// MARK: d8-quality — the importance-aware cache (Apple §18.2)

void ImagePipeline::setImportanceProvider(ImportanceProvider provider)
{
    QMutexLocker lock(&m_mutex);
    m_importance = std::move(provider);
}

ImagePipeline::ImportanceProvider ImagePipeline::importanceProvider() const
{
    QMutexLocker lock(&m_mutex);
    return m_importance;
}

ImagePipeline::ImportanceProvider ImagePipeline::importanceFromIndex(const QString &databasePath)
{
    return [databasePath]() -> QHash<FileId, quint8> {
        // The pipeline's own read-only connection (called on its thread only).
        store::Database db(databasePath, store::Database::Mode::ReadOnly);
        return store::CacheImportanceStore(db).tiers();
    };
}

qint64 ImagePipeline::diskLimitSetting()
{
    return QSettings().value(u"cache/previewLimitBytes"_s, 0).toLongLong();
}

void ImagePipeline::setDiskLimitSetting(qint64 bytes)
{
    QSettings settings;
    if (bytes <= 0)
        settings.remove(u"cache/previewLimitBytes"_s);
    else
        settings.setValue(u"cache/previewLimitBytes"_s,
                          std::clamp(bytes, domain::previewCacheLimitMin, domain::previewCacheLimitMax));
}

qint64 ImagePipeline::effectiveDiskLimit(const QString &cacheDirectory)
{
    if (const qint64 setting = diskLimitSetting(); setting > 0)
        return std::clamp(setting, domain::previewCacheLimitMin, domain::previewCacheLimitMax);
    QDir().mkpath(cacheDirectory);
    const QStorageInfo volume(cacheDirectory);
    return domain::defaultPreviewCacheLimit(volume.isValid() ? volume.bytesAvailable() : -1);
}

void ImagePipeline::setViewerFocus(FileId fileId)
{
    QMutexLocker lock(&m_mutex);
    m_viewerFocus = fileId;
}

void ImagePipeline::setLastTiers(QHash<FileId, quint8> tiers)
{
    QMutexLocker lock(&m_mutex);
    m_protected = QSet<FileId>(tiers.keyBegin(), tiers.keyEnd());
}

qint64 ImagePipeline::relieveMemory(int level)
{
    QMutexLocker lock(&m_mutex);
    domain::MemoryPressurePolicy::Focus focus;
    if (m_viewerFocus)
        focus.current = m_viewerFocus;
    const qint64 freed = m_memory.relieve(level >= 1 ? domain::MemoryPressurePolicy::Level::Critical
                                                     : domain::MemoryPressurePolicy::Level::Warning,
                                          m_protected, focus);
    return freed;
}

qint64 ImagePipeline::memoryBytes() const
{
    QMutexLocker lock(&m_mutex);
    return m_memory.bytes();
}

qint64 ImagePipeline::diskUsage() const
{
    qint64 total = 0;
    QDirIterator it(m_directory, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        total += it.fileInfo().size();
    }
    return total;
}

void ImagePipeline::clearDiskCache()
{
    QDir(m_directory + u"/previews"_s).removeRecursively();
    QDir(m_directory + u"/originals"_s).removeRecursively();
    QMutexLocker lock(&m_mutex);
    m_memory.clear();
    m_variants.clear();
}

} // namespace ncp::media

#include "ImagePipeline.moc"
