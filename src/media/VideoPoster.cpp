// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "VideoPoster.h"
#include "VideoStream.h"
#include "net/PhotosApi.h"

#include <QElapsedTimer>
#include <QLoggingCategory>

#ifndef Q_OS_MACOS
#include <QEventLoop>
#include <QFileInfo>
#include <QMediaPlayer>
#include <QTimer>
#include <QUrl>
#include <QVideoFrame>
#include <QVideoSink>
#endif

#include <algorithm>
#include <cmath>
#include <cstring>
#include <future>

Q_LOGGING_CATEGORY(lcPoster, "ncp.media.poster")

using namespace Qt::StringLiterals;

namespace ncp::media::VideoPoster {

// MARK: Pure parts

QList<double> candidateTimes(double duration)
{
    if (!std::isfinite(duration) || duration <= 0)
        return {0.0};
    // Ported from photos-apple: DevicePreviews.videoFrame — a second in, or a third of a short clip.
    const double first = std::min(1.0, duration / 3);
    QList<double> times{first};
    // A video that is still dark there (a slow fade in, a dark first shot): the middle and a bit later.
    QList<double> later{duration / 2, std::max(first + 1.0, duration / 4)};
    std::sort(later.begin(), later.end());
    for (const double time : later) {
        if (time < duration - 0.05 && time - times.last() >= 0.25)
            times.append(time);
    }
    return times;
}

double meanLuma(const QImage &frame)
{
    if (frame.isNull())
        return 0;
    const QImage small = frame.scaled(32, 32, Qt::IgnoreAspectRatio, Qt::FastTransformation).convertToFormat(QImage::Format_RGB32);
    double sum = 0;
    for (int y = 0; y < small.height(); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(small.constScanLine(y));
        for (int x = 0; x < small.width(); ++x)
            sum += 0.2126 * qRed(line[x]) + 0.7152 * qGreen(line[x]) + 0.0722 * qBlue(line[x]);
    }
    return sum / (255.0 * small.width() * small.height());
}

bool isBlack(const QImage &frame)
{
    // About 6 % of full brightness: a black frame with a little noise or a logo is below it, a dark scene above.
    return frame.isNull() || meanLuma(frame) < 0.06;
}

QImage pick(const QList<double> &times, const std::function<QImage(double)> &frameAt, const std::function<bool()> &stop)
{
    QImage brightest;
    double best = -1;
    for (const double time : times) {
        if (stop && stop())
            break;
        const QImage frame = frameAt(time);
        if (frame.isNull())
            continue;
        if (!isBlack(frame))
            return frame;
        if (const double luma = meanLuma(frame); luma > best) {
            best = luma;
            brightest = frame;
        }
    }
    return brightest;
}

int renderBucket(int bucket)
{
    return std::max(bucket, renderSize);
}

QList<int> storedBuckets(int renderedAt, int requested)
{
    QList<int> buckets;
    for (const int bucket : net::PhotosApi::previewBuckets()) {
        if (bucket <= renderedAt)
            buckets.append(bucket);
    }
    if (!buckets.contains(requested))
        buckets.append(requested);
    std::sort(buckets.begin(), buckets.end());
    return buckets;
}

// MARK: RangeReader

RangeReader::RangeReader(net::Request request, qint64 size, qint64 limit, net::CancelTokenPtr cancel)
    : m_request(std::move(request))
    , m_limit(limit)
    , m_cancel(cancel ? std::move(cancel) : std::make_shared<net::CancelToken>())
    , m_size(size > 0 ? size : -1)
    , m_owner(QThread::currentThread())
{
}

RangeReader::~RangeReader()
{
    if (m_worker) {
        m_worker->quit();
        m_worker->wait();
        delete m_worker;
    }
}

net::Response RangeReader::send(const net::Request &request)
{
    if (QThread::currentThread() == m_owner)
        return net::HttpClient::forCurrentThread().send(request, m_cancel);
    // Another thread (the FFmpeg backend's demuxer): the request runs on the reader's worker thread while this one waits
    // without an event loop (server-verify: a nested loop there ran the demuxer's timers inside its read and crashed).
    QObject *context = nullptr;
    {
        QMutexLocker lock(&m_workerMutex);
        if (!m_worker) {
            m_worker = new QThread;
            m_worker->setObjectName(u"poster-ranges"_s);
            m_workerContext = new QObject;
            m_workerContext->moveToThread(m_worker);
            QObject::connect(m_worker, &QThread::finished, m_workerContext, &QObject::deleteLater);
            m_worker->start();
        }
        context = m_workerContext;
    }
    std::promise<net::Response> promise;
    auto answer = promise.get_future();
    QMetaObject::invokeMethod(
        context,
        [&promise, &request, cancel = m_cancel] {
            try {
                promise.set_value(net::HttpClient::forCurrentThread().send(request, cancel));
            } catch (...) {
                promise.set_exception(std::current_exception());
            }
        },
        Qt::QueuedConnection);
    return answer.get();
}

qint64 RangeReader::size()
{
    QMutexLocker lock(&m_mutex);
    if (m_size < 0 && m_failure == Failure::None)
        fetch(0, 1);
    return m_size;
}

QByteArray RangeReader::read(qint64 offset, qint64 length)
{
    QMutexLocker lock(&m_mutex);
    if (m_size < 0 && m_failure == Failure::None)
        fetch(0, 1);
    if (m_size < 0 || offset < 0 || length <= 0 || offset >= m_size)
        return {};
    const qint64 chunk = offset / chunkBytes;
    while (!m_chunks.contains(chunk)) {
        if (m_failure != Failure::None || m_cancel->isCancelled())
            return {};
        // A reader going straight on (the decoder reading a group of pictures) gets bigger requests: 1, 2, 4 chunks.
        m_run = chunk == m_lastChunk + 1 ? std::min(m_run * 2, 4) : 1;
        m_run = std::max(m_run, 1);
        int count = 1;
        while (count < m_run && !m_chunks.contains(chunk + count) && (chunk + count) * chunkBytes < m_size)
            ++count;
        if (!fetch(chunk, count))
            return {};
    }
    m_lastChunk = std::max(m_lastChunk, chunk);
    const QByteArray &bytes = m_chunks[chunk];
    const qint64 inChunk = offset - chunk * chunkBytes;
    if (inChunk >= bytes.size())
        return {};
    return bytes.mid(inChunk, std::min(length, bytes.size() - inChunk));
}

bool RangeReader::fetch(qint64 firstChunk, int count)
{
    const qint64 offset = firstChunk * chunkBytes;
    qint64 length = qint64(count) * chunkBytes;
    if (m_size > 0)
        length = std::min(length, m_size - offset);
    if (m_fetched + length > m_limit) {
        m_limitReached = true;
        m_failure = Failure::Unreadable;
        m_error = u"more than %1 MiB needed for a frame"_s.arg(m_limit >> 20);
        return false;
    }
    net::Request request = m_request;
    request.header("Range", RangePlan::rangeHeader(offset, length));
    request.timeoutMs = 30'000;
    // A server that ignores the range sends the whole file: never more than the limit is kept.
    request.maxBytes = m_limit;
    QString error;
    Failure failure = Failure::None;
    QByteArray body;
    qint64 total = -1;
    bool tooLarge = false;
    m_mutex.unlock();
    try {
        const auto response = send(request);
        if (response.status == 206) {
            body = response.data.left(length);
            if (const auto known = RangePlan::totalLength(response.header("Content-Range")))
                total = *known;
        } else if (response.status == 200 && response.truncated) {
            // The server ignored the range, and the whole file is more than the limit: stopped there, given up.
            failure = Failure::Unreadable;
            tooLarge = true;
            error = u"the server ignored the byte range of a file larger than %1 MiB"_s.arg(m_limit >> 20);
        } else if (response.status == 200) {
            // The server ignored the range and sent the whole file: fine for a small one, given up for a large one.
            total = response.data.size();
            body = response.data.mid(offset, length);
        } else if (response.status == 404 || response.status == 416) {
            failure = Failure::Unreadable;
            error = u"HTTP %1"_s.arg(response.status);
        } else {
            failure = Failure::Network;
            error = u"HTTP %1"_s.arg(response.status);
        }
    } catch (const net::NetworkError &e) {
        failure = Failure::Network;
        error = e.description();
    }
    m_mutex.lock();
    if (failure != Failure::None) {
        m_failure = failure;
        m_error = error;
        m_limitReached = m_limitReached || tooLarge;
        return false;
    }
    if (m_size < 0)
        m_size = total;
    if (m_size < 0) {
        m_failure = Failure::Unreadable;
        m_error = u"the server did not say the file's length"_s;
        return false;
    }
    m_fetched += body.size();
    for (int i = 0; i < count; ++i) {
        const QByteArray part = body.mid(qsizetype(i) * chunkBytes, chunkBytes);
        if (part.isEmpty())
            break;
        m_chunks.insert(firstChunk + i, part);
    }
    if (!m_chunks.contains(firstChunk)) {
        m_failure = Failure::Network;
        m_error = u"the server sent no data"_s;
        return false;
    }
    return true;
}

qint64 RangeReader::fetched() const
{
    QMutexLocker lock(&m_mutex);
    return m_fetched;
}

bool RangeReader::limitReached() const
{
    QMutexLocker lock(&m_mutex);
    return m_limitReached;
}

Failure RangeReader::failure() const
{
    QMutexLocker lock(&m_mutex);
    if (m_failure == Failure::None && m_cancel->isCancelled())
        return Failure::Network;
    return m_failure;
}

QString RangeReader::error() const
{
    QMutexLocker lock(&m_mutex);
    return m_error;
}

// MARK: RangeDevice

RangeDevice::RangeDevice(RangeReader *reader, QObject *parent)
    : QIODevice(parent)
    , m_reader(reader)
{
}

qint64 RangeDevice::size() const
{
    return m_reader->size();
}

qint64 RangeDevice::readData(char *data, qint64 maxSize)
{
    if (pos() >= size())
        return 0;
    const QByteArray bytes = m_reader->read(pos(), maxSize);
    if (bytes.isEmpty())
        return -1;
    std::memcpy(data, bytes.constData(), size_t(bytes.size()));
    return bytes.size();
}

// MARK: Decoding with Qt Multimedia (FFmpeg backend; Windows and Linux)

#ifndef Q_OS_MACOS
namespace {

/// A muted player (no audio output: nothing is ever heard) reading frames into a sink, in a local event loop of the
/// calling worker thread.
class QtFrameReader
{
public:
    QtFrameReader(int maxPixels, const net::CancelTokenPtr &cancel)
        : m_maxPixels(maxPixels)
        , m_cancel(cancel)
    {
        m_player.setVideoSink(&m_sink);
        QObject::connect(&m_sink, &QVideoSink::videoFrameChanged, &m_loop, [this](const QVideoFrame &frame) {
            if (!frame.isValid() || m_wanted < 0 || double(frame.startTime()) / 1e6 < m_wanted - 0.05)
                return;
            m_frame = frame.toImage();
            m_wanted = -1;
            m_loop.quit();
        });
        QObject::connect(&m_player, &QMediaPlayer::mediaStatusChanged, &m_loop, [this](QMediaPlayer::MediaStatus status) {
            if (status == QMediaPlayer::LoadedMedia || status == QMediaPlayer::InvalidMedia || status == QMediaPlayer::EndOfMedia)
                m_loop.quit();
        });
        QObject::connect(&m_player, &QMediaPlayer::errorOccurred, &m_loop, [this] {
            m_failed = true;
            m_loop.quit();
        });
        m_poll.setInterval(200);
        QObject::connect(&m_poll, &QTimer::timeout, &m_loop, [this] {
            if ((m_cancel && m_cancel->isCancelled()) || m_clock.hasExpired(timeoutMs) || (m_stop && m_stop()))
                m_loop.quit();
        });
    }

    ~QtFrameReader()
    {
        m_player.stop();
        m_player.setSource(QUrl());
    }

    std::function<bool()> m_stop;

    bool open(const QUrl &url, QIODevice *device)
    {
        m_clock.start();
        m_poll.start();
        if (device)
            m_player.setSourceDevice(device, url);
        else
            m_player.setSource(url);
        while (!m_failed && m_player.mediaStatus() != QMediaPlayer::LoadedMedia && !expired()) {
            if (m_player.mediaStatus() == QMediaPlayer::InvalidMedia)
                return false;
            m_loop.exec();
        }
        return !m_failed && m_player.mediaStatus() == QMediaPlayer::LoadedMedia && m_player.hasVideo();
    }

    double duration() const { return double(m_player.duration()) / 1000.0; }

    QImage frameAt(double time)
    {
        m_frame = {};
        m_wanted = time;
        m_player.setPosition(qint64(time * 1000));
        m_player.play();
        while (m_wanted >= 0 && !m_failed && !expired() && m_player.mediaStatus() != QMediaPlayer::EndOfMedia)
            m_loop.exec();
        m_player.pause();
        m_wanted = -1;
        QImage image = m_frame;
        if (!image.isNull() && (image.width() > m_maxPixels || image.height() > m_maxPixels))
            image = image.scaled(m_maxPixels, m_maxPixels, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        return image;
    }

    bool expired() const { return (m_cancel && m_cancel->isCancelled()) || m_clock.hasExpired(timeoutMs) || (m_stop && m_stop()); }

private:
    int m_maxPixels;
    net::CancelTokenPtr m_cancel;
    QEventLoop m_loop;
    QMediaPlayer m_player;
    QVideoSink m_sink;
    QTimer m_poll;
    QElapsedTimer m_clock;
    QImage m_frame;
    double m_wanted = -1;
    bool m_failed = false;
};

Result read(const QUrl &url, QIODevice *device, int maxPixels, const net::CancelTokenPtr &cancel,
            const std::function<bool()> &stop)
{
    Result result;
    QtFrameReader reader(maxPixels, cancel);
    reader.m_stop = stop;
    if (!reader.open(url, device)) {
        result.failure = reader.expired() ? Failure::Network : Failure::Unreadable;
        result.detail = u"the video could not be opened"_s;
        return result;
    }
    result.image = pick(candidateTimes(reader.duration()), [&](double time) { return reader.frameAt(time); },
                        [&] { return reader.expired(); });
    if (result.image.isNull()) {
        result.failure = reader.expired() ? Failure::Network : Failure::Unreadable;
        result.detail = u"no frame"_s;
    }
    return result;
}

} // namespace

Result fromFile(const QString &path, int maxPixels, const net::CancelTokenPtr &cancel)
{
    if (!QFileInfo::exists(path))
        return {{}, Failure::Unreadable, u"no file"_s, 0};
    return read(QUrl::fromLocalFile(path), nullptr, maxPixels, cancel, {});
}

Result fromRemote(RangeReader &reader, const QString &name, int maxPixels)
{
    if (reader.size() < 0)
        return {{}, reader.failure(), reader.error(), reader.fetched()};
    RangeDevice device(&reader);
    device.open(QIODevice::ReadOnly);
    // The name tells the backend the container.
    Result result = read(QUrl(u"poster/"_s + QString::fromLatin1(QUrl::toPercentEncoding(name))), &device, maxPixels,
                         reader.cancelToken(), [&] { return reader.failure() != Failure::None; });
    if (result.image.isNull() && reader.failure() != Failure::None) {
        result.failure = reader.failure();
        result.detail = reader.error();
    }
    result.bytesRead = reader.fetched();
    return result;
}
#endif

} // namespace ncp::media::VideoPoster

