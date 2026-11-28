// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "VideoStream.h"

#include <QLoggingCategory>
#include <QMetaObject>

#include <algorithm>
#include <cstring>

Q_LOGGING_CATEGORY(lcVideo, "ncp.video")

using namespace Qt::StringLiterals;

namespace ncp::media {

namespace RangePlan {

QByteArray rangeHeader(qint64 offset, qint64 length)
{
    return "bytes=" + QByteArray::number(offset) + '-' + QByteArray::number(offset + std::max<qint64>(1, length) - 1);
}

std::optional<qint64> totalLength(const QByteArray &contentRange)
{
    const qsizetype slash = contentRange.lastIndexOf('/');
    if (slash < 0)
        return std::nullopt;
    bool ok = false;
    const qint64 total = contentRange.mid(slash + 1).trimmed().toLongLong(&ok);
    return ok && total >= 0 ? std::optional(total) : std::nullopt;
}

qint64 blockCount(qint64 size)
{
    return size <= 0 ? 0 : (size + blockSize - 1) / blockSize;
}

Fetch next(qint64 demand, qint64 head, qint64 totalBlocks, const QSet<qint64> &cached, const QSet<qint64> &inflight)
{
    const auto missing = [&](qint64 block) { return !cached.contains(block) && !inflight.contains(block); };
    if (demand >= 0 && demand < totalBlocks && missing(demand))
        return {demand, 1};
    const qint64 end = std::min(totalBlocks, head + 1 + readAheadBlocks);
    for (qint64 block = std::max<qint64>(0, head); block < end; ++block) {
        if (!missing(block))
            continue;
        int count = 1;
        while (count < maxRunBlocks && block + count < totalBlocks && missing(block + count))
            ++count;
        return {block, count};
    }
    return {};
}

QList<qint64> evictions(const QList<qint64> &lru, qint64 head)
{
    QList<qint64> result;
    qsizetype excess = lru.size() - cacheBlocks;
    for (const qint64 block : lru) {
        if (excess <= 0)
            break;
        if (block >= head && block <= head + readAheadBlocks)
            continue;
        result.append(block);
        --excess;
    }
    return result;
}

} // namespace RangePlan

VideoStreamDevice::VideoStreamDevice(net::Request request, qint64 size, QObject *parent)
    : QIODevice(parent)
    , m_request(std::move(request))
    , m_size(size)
    , m_cancel(std::make_shared<net::CancelToken>())
{
}

VideoStreamDevice::~VideoStreamDevice()
{
    close();
}

bool VideoStreamDevice::open(OpenMode mode)
{
    if (m_size <= 0 || (mode & WriteOnly))
        return false;
    if (!QIODevice::open(mode | Unbuffered))
        return false;
    {
        QMutexLocker lock(&m_mutex);
        m_stop = false;
        m_error.clear();
    }
    m_cancel->reset();
    m_worker = QThread::create([this] { workerLoop(); });
    m_worker->setObjectName(u"VideoStream"_s);
    m_worker->start();
    return true;
}

void VideoStreamDevice::close()
{
    if (m_worker) {
        {
            QMutexLocker lock(&m_mutex);
            m_stop = true;
            m_changed.wakeAll();
        }
        m_cancel->cancel();
        m_worker->wait();
        delete m_worker;
        m_worker = nullptr;
    }
    if (isOpen())
        QIODevice::close();
}

bool VideoStreamDevice::seek(qint64 pos)
{
    if (pos < 0 || pos > m_size)
        return false;
    return QIODevice::seek(pos);
}

bool VideoStreamDevice::atEnd() const
{
    return pos() >= m_size;
}

qint64 VideoStreamDevice::bytesAvailable() const
{
    // What can be read without waiting: the rest of the current block when it is here.
    QMutexLocker lock(&m_mutex);
    const qint64 block = pos() / RangePlan::blockSize;
    const auto it = m_blocks.constFind(block);
    if (it == m_blocks.constEnd())
        return 0;
    return std::max<qint64>(0, block * RangePlan::blockSize + it->size() - pos());
}

qint64 VideoStreamDevice::bytesFetched() const
{
    QMutexLocker lock(&m_mutex);
    return m_fetched;
}

qint64 VideoStreamDevice::readData(char *data, qint64 maxSize)
{
    const qint64 position = pos();
    if (position >= m_size)
        return 0;
    const qint64 block = position / RangePlan::blockSize;
    QMutexLocker lock(&m_mutex);
    m_head = block;
    while (!m_blocks.contains(block)) {
        if (m_stop || !m_error.isEmpty())
            return -1;
        m_demand = block;
        m_changed.wakeAll();
        m_changed.wait(&m_mutex, 1000);
    }
    const QByteArray &bytes = m_blocks[block];
    const qint64 offset = position - block * RangePlan::blockSize;
    const qint64 count = std::min<qint64>(maxSize, bytes.size() - offset);
    if (count <= 0)
        return -1; // the server sent less than the index said
    std::memcpy(data, bytes.constData() + offset, size_t(count));
    m_lru.removeOne(block);
    m_lru.append(block);
    // Let the worker fill the read-ahead window behind this block.
    m_changed.wakeAll();
    return count;
}

void VideoStreamDevice::workerLoop()
{
    const qint64 total = RangePlan::blockCount(m_size);
    auto &http = net::HttpClient::forCurrentThread();
    while (true) {
        RangePlan::Fetch fetch;
        {
            QMutexLocker lock(&m_mutex);
            while (!m_stop) {
                const QSet<qint64> cached(m_blocks.keyBegin(), m_blocks.keyEnd());
                fetch = RangePlan::next(m_demand, m_head, total, cached, m_inflight);
                if (fetch.isValid() && m_error.isEmpty())
                    break;
                m_changed.wait(&m_mutex, 1000);
            }
            if (m_stop)
                return;
            if (fetch.firstBlock == m_demand)
                m_demand = -1;
            for (int i = 0; i < fetch.count; ++i)
                m_inflight.insert(fetch.firstBlock + i);
        }
        const qint64 offset = fetch.firstBlock * RangePlan::blockSize;
        const qint64 length = std::min<qint64>(qint64(fetch.count) * RangePlan::blockSize, m_size - offset);
        qCDebug(lcVideo) << "fetch blocks" << fetch.firstBlock << "+" << fetch.count;
        net::Request request = m_request;
        request.header("Range", RangePlan::rangeHeader(offset, length));
        request.timeoutMs = 120'000;
        request.retry = true;
        QString error;
        QByteArray body;
        try {
            const auto response = http.send(request, m_cancel);
            if (response.status == 206) {
                body = response.data.left(length);
            } else if (response.status == 200) {
                // The server ignored the range: use the slice of the whole body.
                body = response.data.mid(offset, length);
            } else {
                error = net::NetworkError::fromStatus(response.status, response.data)
                            .value_or(net::NetworkError(net::NetworkError::Kind::Http, {}, response.status))
                            .description();
            }
            if (error.isEmpty() && body.size() < length && offset + body.size() < m_size)
                error = tr("The video ended early.");
        } catch (const net::NetworkError &e) {
            if (e.kind() == net::NetworkError::Kind::Cancelled)
                return;
            error = e.description();
        }
        QMutexLocker lock(&m_mutex);
        for (int i = 0; i < fetch.count; ++i)
            m_inflight.remove(fetch.firstBlock + i);
        if (!error.isEmpty()) {
            qCWarning(lcVideo) << "range fetch failed:" << error;
            m_error = error;
            m_changed.wakeAll();
            QMetaObject::invokeMethod(this, [this, error] { Q_EMIT streamFailed(error); }, Qt::QueuedConnection);
            continue;
        }
        m_fetched += body.size();
        for (int i = 0; i < fetch.count; ++i) {
            const qint64 block = fetch.firstBlock + i;
            const QByteArray part = body.mid(qsizetype(i) * RangePlan::blockSize, RangePlan::blockSize);
            if (part.isEmpty())
                break;
            m_blocks.insert(block, part);
            m_lru.removeOne(block);
            m_lru.append(block);
        }
        for (const qint64 block : RangePlan::evictions(m_lru, m_head)) {
            m_blocks.remove(block);
            m_lru.removeOne(block);
        }
        m_changed.wakeAll();
    }
}

} // namespace ncp::media
