// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The app's HTTP client on QNetworkAccessManager (SPEC §4.2): one per thread, with the app's own certificate trust.
// Worker threads (sync, outbox, backup) use the blocking `send()`, which runs a local event loop; GUI-side code uses
// `start()` and the reply's signals. Ported in spirit from photos-apple: PhotosNetworking/HTTP/*.swift.

#pragma once

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QMutex>
#include <QObject>
#include <QSslCertificate>
#include <QString>
#include <QUrl>

#include <atomic>
#include <exception>
#include <memory>
#include <optional>

class QIODevice;
class QNetworkAccessManager;
class QNetworkReply;

namespace ncp::net {

struct Request
{
    QByteArray method = "GET";
    QUrl url;
    QList<std::pair<QByteArray, QByteArray>> headers;
    QByteArray body;
    /// A body read from a device instead of `body` (uploads). Not owned.
    QIODevice *bodyDevice = nullptr;
    int timeoutMs = 60'000;
    /// Retries transient failures (timeouts, 5xx, 429) with exponential back-off.
    bool retry = false;
    /// Streams the body into this file instead of memory.
    QString downloadTo;
    /// A body kept in memory stops after more than this many bytes (0: no limit); the response is then `truncated`.
    qint64 maxBytes = 0;

    Request &header(const QByteArray &name, const QByteArray &value)
    {
        headers.append({name, value});
        return *this;
    }
};

struct Response
{
    int status = 0;
    QHash<QByteArray, QByteArray> headers; // lower-case names
    QByteArray data;
    QUrl url;
    /// The body grew past the request's `maxBytes`: the transfer was stopped and `data` is incomplete.
    bool truncated = false;

    QByteArray header(const QByteArray &name) const { return headers.value(name.toLower()); }
    bool isSuccess() const { return status >= 200 && status < 300; }
    QString text() const { return QString::fromUtf8(data); }
};

/// A failed request. Thrown by the blocking API, reported by the async one.
class NetworkError : public std::exception
{
public:
    enum class Kind {
        Transport,
        Offline,
        TimedOut,
        Cancelled,
        UntrustedCertificate,
        ClientCertificateRequired,
        Unauthorized,
        Forbidden,
        NotFound,
        Conflict,
        PreconditionFailed,
        Locked,
        InsufficientStorage,
        Maintenance,
        RateLimited,
        Http,
        Ocs,
        InvalidResponse,
        UnsupportedServer,
        /// A file on this computer could not be read (an upload's source) or written (a download's destination): not
        /// the server's or the network's fault.
        LocalFile
    };

    NetworkError(Kind kind, QString message = {}, int status = 0);

    Kind kind() const { return m_kind; }
    int status() const { return m_status; }
    QString message() const { return m_message; }
    /// The certificate the server presented (untrusted certificate).
    QSslCertificate certificate;
    QString host;
    /// Seconds the server asked to wait (`Retry-After` of a 429 or 503); 0 when it did not say.
    int retryAfter = 0;

    /// A sentence for the user.
    QString description() const;
    bool isTransient() const;
    const char *what() const noexcept override;

    static std::optional<NetworkError> fromStatus(int status, const QByteArray &body);
    /// `Retry-After` in seconds (a number of seconds or an HTTP date), at most a day; 0 when absent or not understood.
    static int parseRetryAfter(const QByteArray &header);
    static QString serverMessage(const QByteArray &body);

private:
    Kind m_kind;
    QString m_message;
    int m_status;
    mutable QByteArray m_what;
};

/// A cancellation flag shared between a caller and the work it started.
class CancelToken
{
public:
    void cancel() { m_cancelled.store(true); }
    bool isCancelled() const { return m_cancelled.load(); }
    void reset() { m_cancelled.store(false); }
    /// For the few requests that are part of quitting (the "Add from Phone" link is taken back): not ended by
    /// `HttpClient::beginShutdown()`. Whoever sets it bounds the request itself (a time limit, then `cancel()`).
    void setOutlivesShutdown(bool value) { m_outlivesShutdown.store(value); }
    bool outlivesShutdown() const { return m_outlivesShutdown.load(); }

private:
    std::atomic<bool> m_cancelled{false};
    std::atomic<bool> m_outlivesShutdown{false};
};
using CancelTokenPtr = std::shared_ptr<CancelToken>;

/// Leaf certificates the user trusted explicitly, per host (SPEC §5.1.4). Shared by all threads.
class TrustStore
{
public:
    static TrustStore &instance();
    void setStoragePath(const QString &path);
    bool isTrusted(const QString &host, const QSslCertificate &certificate) const;
    void trust(const QString &host, const QSslCertificate &certificate);
    void forget(const QString &host);
    std::optional<QSslCertificate> trustedCertificate(const QString &host) const;

private:
    void load();
    void save() const;
    mutable QMutex m_mutex;
    QString m_path;
    QHash<QString, QByteArray> m_trusted; // host → DER
};

class HttpClient : public QObject
{
    Q_OBJECT
public:
    /// The client of the calling thread (created on first use, destroyed with the thread).
    static HttpClient &forCurrentThread();

    explicit HttpClient(QObject *parent = nullptr);
    ~HttpClient() override;

    /// Sends and waits (never on the GUI thread for slow requests). Throws `NetworkError` for transport failures;
    /// HTTP error statuses are returned in the response (use `throwIfError`).
    Response send(const Request &request, const CancelTokenPtr &cancel = {});
    /// Starts a request; the caller owns the reply. Certificate handling is installed.
    QNetworkReply *start(const Request &request);

    /// Converts a finished reply into a response or a transport error.
    static Response responseFrom(QNetworkReply *reply);
    static std::optional<NetworkError> transportError(QNetworkReply *reply);
    /// Throws the error an HTTP status stands for (anything but 2xx).
    static void throwIfError(const Response &response);
    /// Same scheme, host (case-insensitive) and port (default ports filled in): where redirects may lead.
    static bool isSameOrigin(const QUrl &a, const QUrl &b);

    /// The app is quitting: every blocking `send()` on any thread (running, waiting to retry, or started later) ends
    /// as `Cancelled` within a poll interval, with or without a cancel token, so no worker thread that waits for a
    /// server keeps the process from ending. Called once (the application's `aboutToQuit`); `resetShutdown` is for
    /// tests.
    static void beginShutdown();
    static bool isShuttingDown();
    static void resetShutdown();

    /// The longest `send()` waits between its own retries because the server asked for it (`Retry-After`). A server
    /// that asks for more gets no further attempt from `send()`: the answer goes to the caller, who reads
    /// `NetworkError::retryAfter` and comes back later.
    static constexpr int maxRetryAfterWait = 20;

    QNetworkAccessManager *manager() const { return m_manager; }

private:
    Response sendOnce(const Request &request, const CancelTokenPtr &cancel);
    QNetworkAccessManager *m_manager;
};

} // namespace ncp::net
