// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Video streaming (SPEC §5.5, Apple §5.5.3): a random-access QIODevice over the byte ranges of a remote original,
// fetched with the app's own HttpClient (so certificates the user trusted and client certificates apply), in blocks
// of 1 MiB, with a small read-ahead cache. `QMediaPlayer::setSourceDevice` reads it from the media backend's own
// thread (FFmpeg's demuxer, AVFoundation's resource loader queue); reads block there until their block has arrived.
// Ported in spirit from photos-apple: PhotosMedia/VideoStreaming.swift.

#pragma once

#include "net/Http.h"

#include <QHash>
#include <QIODevice>
#include <QList>
#include <QMutex>
#include <QSet>
#include <QThread>
#include <QWaitCondition>

#include <optional>

namespace ncp::media {

/// The pure parts of the streaming: range headers and which blocks to fetch next (unit-tested).
namespace RangePlan {
inline constexpr qint64 blockSize = 1 << 20;
/// Blocks read ahead of the read position.
inline constexpr int readAheadBlocks = 4;
/// Blocks fetched by one request at most (4 MiB).
inline constexpr int maxRunBlocks = 4;
/// Blocks kept in memory.
inline constexpr int cacheBlocks = 24;

/// `bytes=first-last` for `length` bytes from `offset`.
QByteArray rangeHeader(qint64 offset, qint64 length);
/// The total length from `Content-Range: bytes 0-1/12345`; nothing when unknown (`*`) or malformed.
std::optional<qint64> totalLength(const QByteArray &contentRange);
qint64 blockCount(qint64 size);

struct Fetch
{
    qint64 firstBlock = -1;
    int count = 0;
    bool isValid() const { return firstBlock >= 0 && count > 0; }
};
/// What to fetch next: the block a reader waits for (alone, so playback starts or resumes at once), else the first
/// missing blocks from the read-ahead window after `head` on, up to `maxRunBlocks` in one request (a run may go past
/// the window, so steady playback fetches 4 MiB at a time).
Fetch next(qint64 demand, qint64 head, qint64 totalBlocks, const QSet<qint64> &cached, const QSet<qint64> &inflight);
/// Blocks to drop so at most `cacheBlocks` stay: least recently used first, never the window `[head, head + ahead]`.
QList<qint64> evictions(const QList<qint64> &lru, qint64 head);
} // namespace RangePlan

class VideoStreamDevice : public QIODevice
{
    Q_OBJECT
public:
    /// `request` carries the URL and headers of the original; `size` is its length in bytes (from the index).
    VideoStreamDevice(net::Request request, qint64 size, QObject *parent = nullptr);
    ~VideoStreamDevice() override;

    bool open(OpenMode mode) override;
    void close() override;
    bool isSequential() const override { return false; }
    qint64 size() const override { return m_size; }
    bool seek(qint64 pos) override;
    bool atEnd() const override;
    qint64 bytesAvailable() const override;

    /// Bytes fetched so far (for diagnostics and tests).
    qint64 bytesFetched() const;

Q_SIGNALS:
    /// A range could not be fetched (queued to the device's thread); the player should fall back to a download.
    void streamFailed(const QString &message);

protected:
    qint64 readData(char *data, qint64 maxSize) override;
    qint64 writeData(const char *, qint64) override { return -1; }

private:
    void workerLoop();

    net::Request m_request;
    qint64 m_size;
    QThread *m_worker = nullptr;
    net::CancelTokenPtr m_cancel;

    mutable QMutex m_mutex;
    QWaitCondition m_changed;
    QHash<qint64, QByteArray> m_blocks;
    QList<qint64> m_lru; // least recently used first
    QSet<qint64> m_inflight;
    qint64 m_demand = -1;
    qint64 m_head = 0;
    qint64 m_fetched = 0;
    bool m_stop = false;
    QString m_error;
};

} // namespace ncp::media
