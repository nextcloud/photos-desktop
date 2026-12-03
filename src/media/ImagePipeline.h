// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Previews and originals (SPEC §5.5, SPEC-2026-11-27 §5.5): memory cache → disk cache → server, with queueing (newest
// request first), cancellation of loads nobody waits for, decoding on a thread pool, local thumbnails when the server
// has no preview, and trimming of the disk caches (least recently used first). One per account. Ported in spirit from
// photos-apple: PhotosMedia/ImagePipeline.swift, PreviewCache.swift.

#pragma once

#include "MemoryImageCache.h"
#include "model/Model.h"
#include "net/Client.h"

#include <QHash>
#include <QImage>
#include <QMutex>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QThread>

#include <deque>
#include <functional>
#include <memory>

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
    /// Edit renditions (D5): the rendering digest of the photo's edit recipe; the preview is delivered edited.
    QString edit;
    /// memory-perf: decoded for a tile of this many device pixels (domain::TileDecode::step; 0: the bucket's size):
    /// `fill` (cropped square tiles): the shorter side covers it, else the longer side is this long.
    int side = 0;
    bool fill = true;
    /// memory-perf: or decoded to cover this box (QML's `sourceSize` of a cropped Image); used when valid.
    QSize box;

    QString cacheKey() const;
};

/// Edit renditions (D5, SPEC §7.15): turns a decoded preview into the edited picture the grid and the viewer show.
/// Implemented by the edit library; called on the decoding threads.
class RenditionHook
{
public:
    virtual ~RenditionHook() = default;
    /// The current tag (rendering digest) of a file's edit; empty when it shows the original.
    virtual QString tag(FileId fileId) const = 0;
    /// A rendition made before (disk cache), or a null image.
    virtual QImage cachedRendition(const ImageKey &key) const = 0;
    /// The edited version of `preview` (and keeps it in the disk cache); `preview` itself when it cannot be edited.
    virtual QImage render(const ImageKey &key, const QImage &preview) const = 0;
};

class PipelineWorker;

/// An original is downloaded to make a thumbnail only up to this size (a larger one stays without).
inline constexpr qint64 maxThumbnailOriginalBytes = qint64(50) * 1024 * 1024;

class ImagePipeline : public QObject
{
    Q_OBJECT
public:
    ImagePipeline(QString cacheDirectory, net::ServerConnection connection, QObject *parent = nullptr);
    ~ImagePipeline() override;

    /// Thread-safe memory-cache lookup. memory-perf: for a key with a `side`, a larger decode of the same preview that
    /// is cheap to show (domain::TileDecode::reusable) serves too; `usedKey` is the cache key of what was found.
    QImage cached(const ImageKey &key, QString *usedKey = nullptr) const;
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

    /// testdata: the path of a file (`/Photos/a.heic`, see `MediaItem::path`), for local thumbnails of files the
    /// server has no preview of (HEIC without a provider, RAW) when the key carries no path. Called on the worker thread.
    using PathResolver = std::function<QString(FileId)>;
    void setPathResolver(PathResolver resolver);
    PathResolver pathResolver() const;
    /// A resolver reading the account's index (`media.path`) with a read-only connection per thread.
    static PathResolver pathsFromIndex(const QString &databasePath);

    // media-finish: poster frames of videos without a server preview (VideoPoster). A local copy of the original (an
    // offline file, the desktop client's copy) is read instead of byte ranges; called on a worker thread.
    using LocalCopyResolver = std::function<QString(FileId, const QString &etag)>;
    void setLocalCopyResolver(LocalCopyResolver resolver);
    LocalCopyResolver localCopyResolver() const;
    /// A metered connection: no byte ranges of videos are read for posters (as the Apple app in Low Data Mode).
    void setConstrained(bool constrained) { m_constrained = constrained; }
    bool isConstrained() const { return m_constrained; }

    /// memory-perf: smart offline's kept previews (SPEC §7.19): the file of a kept preview at least `bucket` px of this
    /// version, read before the server is asked (decoded to the size asked for, not copied into the cache). Any thread.
    using KeptPreviewResolver = std::function<QString(FileId, const QString &etag, int bucket)>;
    void setKeptPreviewResolver(KeptPreviewResolver resolver);
    KeptPreviewResolver keptPreviewResolver() const;

    // Edit renditions (D5)
    void setRenditionHook(std::shared_ptr<RenditionHook> hook);
    std::shared_ptr<RenditionHook> renditionHook() const;
    /// The edit tag to put in an `ImageKey` of this file (empty: the original).
    QString renditionTag(FileId fileId) const;
    /// The edits of these files changed: views reload them (`loaded` with an empty cache key).
    void renditionsChanged(const QList<FileId> &fileIds);

    void setDiskLimit(qint64 bytes);
    qint64 diskLimit() const { return m_diskLimit; }
    qint64 diskUsage() const;

    // d8-quality: the importance-aware cache (SPEC §5.5, Apple §18.2).
    /// The eviction tier of every photo that matters (CacheImportance::tier); called on the pipeline's thread when the
    /// disk cache is trimmed.
    using ImportanceProvider = std::function<QHash<FileId, quint8>()>;
    void setImportanceProvider(ImportanceProvider provider);
    ImportanceProvider importanceProvider() const;
    static ImportanceProvider importanceFromIndex(const QString &databasePath);
    /// The user's limit for previews on disk (Settings › Storage; 0: automatic), per computer.
    static qint64 diskLimitSetting();
    static void setDiskLimitSetting(qint64 bytes);
    /// The limit in effect: the setting, else a twentieth of the free space of the cache's disk (512 MB – 4 GB).
    static qint64 effectiveDiskLimit(const QString &cacheDirectory);
    /// The photo the viewer shows: under memory pressure its decodes stay.
    void setViewerFocus(FileId fileId);
    /// Gives back decoded previews (0: warning, 1: critical); returns the bytes freed.
    qint64 relieveMemory(int level);
    qint64 memoryBytes() const;
    /// Trims the disk cache now (on the pipeline's thread).
    void trimNow() { Q_EMIT trimQueued(); }
    void setLastTiers(QHash<FileId, quint8> tiers);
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
    mutable MemoryImageCache m_memory; // d8-quality: LRU with a byte budget and memory-pressure policy (Apple §18.2.4)
    FileId m_viewerFocus = 0;
    QSet<FileId> m_protected; // tiles of photos that matter most (tier ≥ 3 at the last trim)
    // memory-perf: the decodes of each file in the memory cache (kept in step with it by its removal handler).
    QHash<FileId, QList<ImageKey>> m_variants;
    const QImage *findLocked(const ImageKey &key, QString *usedKey) const;
    QSet<QString> m_requested;
    std::atomic<qint64> m_diskLimit;
    std::shared_ptr<RenditionHook> m_renditionHook; // guarded by m_mutex
    PathResolver m_pathResolver;                     // guarded by m_mutex (testdata)
    LocalCopyResolver m_localCopyResolver;           // guarded by m_mutex (media-finish)
    KeptPreviewResolver m_keptPreviewResolver;       // guarded by m_mutex (memory-perf)
    std::atomic<bool> m_constrained = false;         // media-finish
    ImportanceProvider m_importance;                 // guarded by m_mutex (d8-quality)
};

/// Disk paths of the caches (shared with the worker and tests).
namespace CachePaths {
QString preview(const QString &root, const ImageKey &key);
QString original(const QString &root, FileId fileId, const QString &etag, const QString &name);
} // namespace CachePaths

} // namespace ncp::media

Q_DECLARE_METATYPE(ncp::media::ImageKey)
Q_DECLARE_METATYPE(ncp::MediaItem)
