// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Bandwidth limits (SPEC §7.17.2, Settings › Backup): one limit for uploads and one for downloads, shared by every
// transfer of the app (all threads together stay under it). Uploads — manual ones and the backup, which both go through
// `net::Uploader` — read their body through a `ThrottledDevice`; file downloads (`Request::downloadTo`: offline files,
// renditions) read the reply no faster than the limit (a small read buffer makes TCP slow the server down). Previews,
// the viewer's originals and streamed videos are what the user waits for and are never limited.
//
// "Automatic" limits only on a metered connection (a phone's hotspot, a metered Wi-Fi or mobile network as the
// system reports it, QNetworkInformation): uploads to `automaticUploadKBps`, downloads to `automaticDownloadKBps`;
// unlimited otherwise.

#pragma once

#include "Http.h"

#include <QIODevice>
#include <QMutex>
#include <QPointer>

#include <functional>

namespace ncp::net {

/// A token bucket: `rate` bytes per second, bursts of at most a quarter second (at least `minimumBurst`). Thread-safe.
class RateLimiter
{
public:
    /// Milliseconds of a monotonic clock (injectable for tests).
    using Clock = std::function<qint64()>;
    static constexpr qint64 minimumBurst = 16 * 1024;

    explicit RateLimiter(Clock clock = {});

    /// Bytes per second; 0: unlimited.
    void setRate(qint64 bytesPerSecond);
    qint64 rate() const;
    bool isLimited() const { return rate() > 0; }

    /// Takes up to `wanted` bytes that may go now (all of them when unlimited); 0 when the bucket is empty.
    qint64 grant(qint64 wanted);
    /// Milliseconds until at least one more byte may go (0 when some may go now or when unlimited).
    qint64 waitMs() const;
    /// Blocks (in short sleeps) until some of `wanted` may go and takes it; 0 when cancelled.
    qint64 acquire(qint64 wanted, const CancelTokenPtr &cancel = {});

private:
    void refill(qint64 now) const;
    qint64 burst() const;

    Clock m_clock;
    mutable QMutex m_mutex;
    qint64 m_rate = 0;
    mutable double m_tokens = 0;
    mutable qint64 m_last = -1;
};

/// The app's two limits.
namespace Bandwidth {
RateLimiter &upload();
RateLimiter &download();

enum class Mode { None, Automatic, Limit };
QString toString(Mode mode);
Mode modeFromString(const QString &text);

inline constexpr int automaticUploadKBps = 500;
inline constexpr int automaticDownloadKBps = 1000;

/// The limit in bytes per second a setting stands for now (0: unlimited). KB are 1000 bytes, as in the desktop client.
qint64 effectiveRate(Mode mode, int limitKBps, bool metered, bool upload);
} // namespace Bandwidth

/// Reads another device no faster than a RateLimiter allows (an upload's body). Blocks in `readData` for at most the
/// time one piece needs, so the reading thread's event loop keeps running.
class ThrottledDevice : public QIODevice
{
    Q_OBJECT
public:
    ThrottledDevice(QIODevice *source, RateLimiter &limiter, CancelTokenPtr cancel = {}, QObject *parent = nullptr);

    bool open(OpenMode mode) override;
    bool isSequential() const override { return m_source->isSequential(); }
    qint64 size() const override { return m_source->size(); }
    bool seek(qint64 pos) override;
    bool reset() override { return seek(0); }
    bool atEnd() const override { return m_source->atEnd(); }
    qint64 bytesAvailable() const override { return m_source->bytesAvailable(); }

protected:
    qint64 readData(char *data, qint64 maxSize) override;
    qint64 writeData(const char *, qint64) override { return -1; }

private:
    QIODevice *m_source;
    RateLimiter &m_limiter;
    CancelTokenPtr m_cancel;
};

} // namespace ncp::net
