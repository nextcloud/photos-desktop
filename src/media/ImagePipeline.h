// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Previews and originals (SPEC §4.6, §5.5): memory cache → disk cache → server, with queueing (newest request first),
// cancellation of loads nobody waits for, decoding on a thread pool, local thumbnails when the server has no preview,
// and trimming of the disk caches (least recently used first). One per account.
// Ported in spirit from photos-apple: PhotosMedia/ImagePipeline.swift, PreviewCache.swift.

#pragma once

#include "model/Model.h"
#include "net/Client.h"

#include <QCache>
#include <QHash>
#include <QImage>
#include <QMutex>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QThread>

#include <deque>

class QNetworkReply;
class QTimer;

namespace ncp::media {

struct ImageKey
{
    FileId fileId = 0;
    QString etag;
    int bucket = 256;
    QString mimeType;
    /// A DAV path below the root for collection children (originals are fetched there).
    QString path;
    bool hasPreview = true;
    /// Public album token: previews via publicPreview, no credentials.
    QString publicToken;

    QString cacheKey() const;
};

class PipelineWorker;

class ImagePipeline : public QObject
{
    Q_OBJECT
public:
    ImagePipeline(QString cacheDirectory, net::ServerConnection connection, QObject *parent = nullptr);
    ~ImagePipeline() override;

    /// Thread-safe memory-cache lookup.
    QImage cached(const ImageKey &key) const;
    /// The largest cached preview of a file at or below `bucket`, else any cached one (placeholders while loading).
    QImage bestCached(FileId fileId, const QString &etag, int bucket) const;
    /// Starts loading (no-op when cached or already queued). Higher priority first; equal priority: newest first.
    void request(const ImageKey &key, int priority = 0);
    void cancel(const ImageKey &key);
    /// Drops queued requests that are not in `keep` (grid scrolled away).
    void retainOnly(const QSet<QString> &keep);

    /// A cached original on disk, if any.
    QString cachedOriginal(FileId fileId, const QString &etag) const;
    /// Downloads an original (signals `originalReady` / `originalFailed`).
    void fetchOriginal(const MediaItem &item);

    void setDiskLimit(qint64 bytes);
    qint64 diskUsage() const;
    void clearDiskCache();
    QString cacheDirectory() const { return m_directory; }

    // Called by the worker.
    void insert(const ImageKey &key, const QImage &image);

Q_SIGNALS:
    void loaded(const QString &cacheKey, ncp::FileId fileId, int bucket);
    void failed(const QString &cacheKey, ncp::FileId fileId, const QString &message);
    void originalProgress(ncp::FileId fileId, qint64 received, qint64 total);
    void originalReady(ncp::FileId fileId, const QString &path);
    void originalFailed(ncp::FileId fileId, const QString &message);
    // To the worker.
    void requestQueued(const ncp::media::ImageKey &key, int priority);
    void cancelQueued(const QString &cacheKey);
    void retainQueued(const QSet<QString> &keep);
    void originalQueued(const ncp::MediaItem &item);
    void trimQueued();

private:
    QString m_directory;
    QThread m_thread;
    PipelineWorker *m_worker = nullptr;
    mutable QMutex m_mutex;
    QCache<QString, QImage> m_memory;
    QHash<FileId, QList<int>> m_bucketsByFile;
    QSet<QString> m_requested;
    std::atomic<qint64> m_diskLimit;
};

/// Disk paths of the caches (shared with the worker and tests).
namespace CachePaths {
QString preview(const QString &root, const ImageKey &key);
QString original(const QString &root, FileId fileId, const QString &etag, const QString &name);
} // namespace CachePaths

} // namespace ncp::media

Q_DECLARE_METATYPE(ncp::media::ImageKey)
Q_DECLARE_METATYPE(ncp::MediaItem)
