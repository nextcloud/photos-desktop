// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Poster frames made on this computer (SPEC §4.6, Apple §20.1) for videos the server has no preview of: a server
// without the Movie preview provider (the default configuration) has none, and the grid and the viewer would show
// empty tiles. One frame is read — a second in, or a third of a short clip, past a fade from black — and the
// pipeline keeps it in the preview cache like a server preview (WebP, every bucket up to its size).
//
// Where the bytes come from: a local copy first (the cached original, an offline file, the desktop client's synced
// copy); otherwise byte ranges of the original read through the app's own HttpClient (its certificates and client
// certificates), small ones (256 KiB) and at most `maxRemoteBytes` of the file — never the whole file. A frame near
// the start needs the container's index and the first group of pictures: a few hundred KiB to a few MiB, also when
// the index (`moov`) sits at the end of the file. Byte ranges work on every Nextcloud (WebDAV GET), so there is no
// reason to download whole files for a picture; a video that needs more than the limit stays without a poster.
//
// Decoding: AVFoundation on the Mac (AVAssetImageGenerator; remote files through an AVAssetResourceLoader delegate
// served on the calling thread), Qt Multimedia's FFmpeg backend elsewhere (a muted QMediaPlayer into a QVideoSink,
// reading a QIODevice over the ranges). Blocking; for worker threads only, never the GUI thread.
// Ported in spirit from photos-apple: PhotosMedia/DevicePreviews.swift (videoFrame, remoteVideoFrame).

#pragma once

#include "net/Http.h"

#include <QHash>
#include <QIODevice>
#include <QImage>
#include <QList>
#include <QMutex>
#include <QThread>

#include <functional>

namespace ncp::media::VideoPoster {

/// At most this much of a remote video is read for its frame.
inline constexpr qint64 maxRemoteBytes = qint64(16) << 20;
/// Range requests for a frame: small, so little is read past what the decoder needs.
inline constexpr qint64 chunkBytes = qint64(256) << 10;
/// A frame that has not come after this long is given up (a stalled server).
inline constexpr int timeoutMs = 30'000;
/// The smallest size a poster is made at: one decode serves the grid, covers and the viewer.
inline constexpr int renderSize = 1024;

// MARK: The pure parts (unit-tested)

/// The times tried, in order: a second in (past a fade from black) or a third of a short clip first (Apple's choice),
/// then later ones for a video that starts dark. Never past the end; `{0}` when the duration is unknown.
QList<double> candidateTimes(double durationSeconds);
/// The mean luminance of a frame, 0…1 (on a small copy).
double meanLuma(const QImage &frame);
/// A frame that is (nearly) black or empty: not used as a poster when a later one is better.
bool isBlack(const QImage &frame);
/// Reads frames at `times` in order and keeps the first that is not black; when all are black, the brightest.
/// `frameAt` returns a null image for a time it could not read; `stop` ends the search early (cancelled, failed).
QImage pick(const QList<double> &times, const std::function<QImage(double)> &frameAt,
            const std::function<bool()> &stop = {});
/// The size a poster for `bucket` is made at: at least `renderSize`.
int renderBucket(int bucket);
/// The buckets a poster made at `renderedAt` (its longer side) is stored under: every standard bucket up to it, and
/// the one asked for.
QList<int> storedBuckets(int renderedAt, int requested);

// MARK: Reading

enum class Failure {
    None,
    /// The file has no readable video, or needed more than `maxRemoteBytes`: remembered, not asked again.
    Unreadable,
    /// Offline, a server error, a timeout, cancelled: tried again later.
    Network,
};

struct Result
{
    QImage image;
    Failure failure = Failure::None;
    QString detail;
    qint64 bytesRead = 0;
};

/// Byte ranges of a remote file, read on demand (blocking), in `chunkBytes` pieces that are kept for the reader's life,
/// at most `limit` bytes in all. Thread-safe (the FFmpeg backend reads from its own threads). Requests run on the thread
/// that made the reader; a read from any other thread waits for a request on the reader's own worker thread, so no
/// event loop ever runs on the caller's thread (the FFmpeg demuxer's own timers would re-enter it and crash).
class RangeReader
{
public:
    /// `request` carries the URL and headers of the original; `size` its length when known (else learnt from the first
    /// answer's `Content-Range`).
    RangeReader(net::Request request, qint64 size, qint64 limit = maxRemoteBytes, net::CancelTokenPtr cancel = {});
    ~RangeReader();
    RangeReader(const RangeReader &) = delete;
    RangeReader &operator=(const RangeReader &) = delete;

    /// The file's length; fetches the first chunk to learn it when unknown. -1 when it cannot be read.
    qint64 size();
    /// Up to `length` bytes at `offset` (fewer at the end of the file, at most to the end of a chunk); empty when the
    /// reading stopped (limit, error, cancelled — see `failure()`).
    QByteArray read(qint64 offset, qint64 length);

    qint64 fetched() const;
    bool limitReached() const;
    /// Why reading stopped; `None` while it goes on.
    Failure failure() const;
    QString error() const;
    net::CancelTokenPtr cancelToken() const { return m_cancel; }

private:
    bool fetch(qint64 firstChunk, int count); // with m_mutex held; unlocks it during the request
    net::Response send(const net::Request &request);

    net::Request m_request;
    qint64 m_limit;
    net::CancelTokenPtr m_cancel;
    mutable QMutex m_mutex;
    qint64 m_size;
    QHash<qint64, QByteArray> m_chunks;
    qint64 m_fetched = 0;
    qint64 m_lastChunk = -2;
    int m_run = 0;
    bool m_limitReached = false;
    Failure m_failure = Failure::None;
    QString m_error;
    QThread *m_owner;
    QMutex m_workerMutex;
    QThread *m_worker = nullptr;
    QObject *m_workerContext = nullptr;
};

/// A random-access QIODevice over a RangeReader (for QMediaPlayer::setSourceDevice).
class RangeDevice : public QIODevice
{
    Q_OBJECT
public:
    explicit RangeDevice(RangeReader *reader, QObject *parent = nullptr);
    bool isSequential() const override { return false; }
    qint64 size() const override;
    bool atEnd() const override { return pos() >= size(); }

protected:
    qint64 readData(char *data, qint64 maxSize) override;
    qint64 writeData(const char *, qint64) override { return -1; }

private:
    RangeReader *m_reader;
};

/// The poster of a local video file, at most `maxPixels` on its longer side.
Result fromFile(const QString &path, int maxPixels, const net::CancelTokenPtr &cancel = {});
/// The poster of a remote video, read through `reader`. `name` gives the container (its suffix).
Result fromRemote(RangeReader &reader, const QString &name, int maxPixels);

} // namespace ncp::media::VideoPoster
