// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Bandwidth.h"

#include <QElapsedTimer>
#include <QThread>

#include <algorithm>
#include <cmath>

using namespace Qt::StringLiterals;

namespace ncp::net {

namespace {
qint64 monotonicMs()
{
    static QElapsedTimer timer = [] {
        QElapsedTimer started;
        started.start();
        return started;
    }();
    return timer.elapsed();
}

/// Reads are not split smaller than this while waiting (no one-byte reads at low rates).
constexpr qint64 smallestPiece = 4096;
/// A device read takes at most this much at once (keeps the bursts small).
constexpr qint64 largestPiece = 32 * 1024;
} // namespace

RateLimiter::RateLimiter(Clock clock)
    : m_clock(clock ? std::move(clock) : Clock(monotonicMs))
{
}

void RateLimiter::setRate(qint64 bytesPerSecond)
{
    QMutexLocker lock(&m_mutex);
    const qint64 rate = std::max<qint64>(0, bytesPerSecond);
    if (rate == m_rate)
        return;
    m_rate = rate;
    // A new limit starts with a full bucket (no stall right after a change).
    m_tokens = double(burst());
    m_last = m_clock();
}

qint64 RateLimiter::rate() const
{
    QMutexLocker lock(&m_mutex);
    return m_rate;
}

qint64 RateLimiter::burst() const
{
    return std::max(minimumBurst, m_rate / 4);
}

void RateLimiter::refill(qint64 now) const
{
    if (m_last < 0)
        m_last = now;
    const qint64 elapsed = std::max<qint64>(0, now - m_last);
    m_last = now;
    m_tokens = std::min(double(burst()), m_tokens + double(elapsed) * double(m_rate) / 1000.0);
}

qint64 RateLimiter::grant(qint64 wanted)
{
    QMutexLocker lock(&m_mutex);
    if (m_rate <= 0 || wanted <= 0)
        return std::max<qint64>(0, wanted);
    refill(m_clock());
    const qint64 granted = std::min<qint64>(wanted, qint64(std::floor(m_tokens)));
    if (granted <= 0)
        return 0;
    m_tokens -= double(granted);
    return granted;
}

qint64 RateLimiter::waitMs() const
{
    QMutexLocker lock(&m_mutex);
    if (m_rate <= 0)
        return 0;
    refill(m_clock());
    if (m_tokens >= 1)
        return 0;
    return std::max<qint64>(1, qint64(std::ceil((1.0 - m_tokens) * 1000.0 / double(m_rate))));
}

qint64 RateLimiter::acquire(qint64 wanted, const CancelTokenPtr &cancel)
{
    if (wanted <= 0)
        return 0;
    for (;;) {
        if (cancel && cancel->isCancelled())
            return 0;
        qint64 wait = 0;
        {
            QMutexLocker lock(&m_mutex);
            if (m_rate <= 0)
                return wanted;
            refill(m_clock());
            // Wait for a useful piece, not single bytes (a piece is never more than the bucket can hold).
            const qint64 needed = std::min({wanted, smallestPiece, burst()});
            if (m_tokens >= double(needed)) {
                const qint64 granted = std::min<qint64>(wanted, qint64(std::floor(m_tokens)));
                m_tokens -= double(granted);
                return granted;
            }
            wait = qint64(std::ceil((double(needed) - m_tokens) * 1000.0 / double(m_rate)));
        }
        QThread::msleep(ulong(std::clamp<qint64>(wait, 1, 50)));
    }
}

namespace Bandwidth {

RateLimiter &upload()
{
    static RateLimiter limiter;
    return limiter;
}

RateLimiter &download()
{
    static RateLimiter limiter;
    return limiter;
}

QString toString(Mode mode)
{
    switch (mode) {
    case Mode::None:
        return u"none"_s;
    case Mode::Automatic:
        return u"automatic"_s;
    case Mode::Limit:
        return u"limit"_s;
    }
    return u"none"_s;
}

Mode modeFromString(const QString &text)
{
    if (text == u"automatic")
        return Mode::Automatic;
    if (text == u"limit")
        return Mode::Limit;
    return Mode::None;
}

qint64 effectiveRate(Mode mode, int limitKBps, bool metered, bool upload)
{
    switch (mode) {
    case Mode::None:
        return 0;
    case Mode::Automatic:
        return metered ? qint64(upload ? automaticUploadKBps : automaticDownloadKBps) * 1000 : 0;
    case Mode::Limit:
        return std::max(1, limitKBps) * qint64(1000);
    }
    return 0;
}

} // namespace Bandwidth

// MARK: ThrottledDevice

ThrottledDevice::ThrottledDevice(QIODevice *source, RateLimiter &limiter, CancelTokenPtr cancel, QObject *parent)
    : QIODevice(parent)
    , m_source(source)
    , m_limiter(limiter)
    , m_cancel(std::move(cancel))
{
}

bool ThrottledDevice::open(OpenMode mode)
{
    if (!m_source->isOpen() && !m_source->open(mode))
        return false;
    return QIODevice::open(mode | Unbuffered);
}

bool ThrottledDevice::seek(qint64 pos)
{
    if (!m_source->seek(pos))
        return false;
    return QIODevice::seek(pos);
}

qint64 ThrottledDevice::readData(char *data, qint64 maxSize)
{
    if (maxSize <= 0)
        return 0;
    if (m_source->atEnd())
        return 0;
    const qint64 allowed = m_limiter.acquire(std::min(maxSize, largestPiece), m_cancel);
    if (allowed <= 0)
        return -1; // cancelled
    return m_source->read(data, allowed);
}

} // namespace ncp::net
