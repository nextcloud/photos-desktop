// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Http.h"
#include "Bandwidth.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QLoggingCategory>
#include <QNetworkAccessManager>
#include <QNetworkCookie>
#include <QNetworkCookieJar>
#include <QNetworkReply>
#include <QSaveFile>
#include <QSslError>
#include <QThread>
#include <QThreadStorage>
#include <QTimer>
#include <QTimeZone>

#include <algorithm>
#include <cmath>

Q_LOGGING_CATEGORY(lcHttp, "ncp.net")

namespace ncp::net {

NetworkError::NetworkError(Kind kind, QString message, int status)
    : m_kind(kind)
    , m_message(std::move(message))
    , m_status(status)
{
}

QString NetworkError::description() const
{
    switch (m_kind) {
    case Kind::Transport:
        return m_message.isEmpty() ? QCoreApplication::translate("NetworkError", "The connection failed.") : m_message;
    case Kind::Offline:
        return QCoreApplication::translate("NetworkError", "You are offline.");
    case Kind::TimedOut:
        return QCoreApplication::translate("NetworkError", "The server did not respond in time.");
    case Kind::Cancelled:
        return QCoreApplication::translate("NetworkError", "Cancelled.");
    case Kind::UntrustedCertificate:
        return QCoreApplication::translate("NetworkError", "The certificate of %1 is not trusted.").arg(host);
    case Kind::ClientCertificateRequired:
        return QCoreApplication::translate("NetworkError", "%1 requires a client certificate.").arg(host);
    case Kind::Unauthorized:
        return QCoreApplication::translate("NetworkError", "Your login is no longer valid. Please sign in again.");
    case Kind::Forbidden:
        return m_message.isEmpty() ? QCoreApplication::translate("NetworkError", "You don't have permission to do this.") : m_message;
    case Kind::NotFound:
        return QCoreApplication::translate("NetworkError", "The item no longer exists on the server.");
    case Kind::Conflict:
        return QCoreApplication::translate("NetworkError", "The item already exists or its folder is missing.");
    case Kind::PreconditionFailed:
        return QCoreApplication::translate("NetworkError", "The server rejected the request (precondition failed).");
    case Kind::Locked:
        return QCoreApplication::translate("NetworkError", "The file is locked.");
    case Kind::InsufficientStorage:
        return QCoreApplication::translate("NetworkError", "There is not enough space on the server.");
    case Kind::Maintenance:
        return QCoreApplication::translate("NetworkError", "The server is in maintenance mode.");
    case Kind::RateLimited:
        return QCoreApplication::translate("NetworkError", "Too many requests. Please try again later.");
    case Kind::Http:
        return m_message.isEmpty() ? QCoreApplication::translate("NetworkError", "The server returned an error (%1).").arg(m_status)
                                   : QStringLiteral("%1 (%2)").arg(m_message).arg(m_status);
    case Kind::Ocs:
        return m_message.isEmpty() ? QCoreApplication::translate("NetworkError", "The server returned an error (%1).").arg(m_status)
                                   : QStringLiteral("%1 (%2)").arg(m_message).arg(m_status);
    case Kind::InvalidResponse:
        return QCoreApplication::translate("NetworkError", "The server sent an unexpected response: %1").arg(m_message);
    case Kind::UnsupportedServer:
        return m_message;
    case Kind::LocalFile:
        return m_message.isEmpty() ? QCoreApplication::translate("NetworkError", "The file could not be read.")
                                   : m_message;
    }
    return m_message;
}

bool NetworkError::isTransient() const
{
    switch (m_kind) {
    case Kind::Offline:
    case Kind::TimedOut:
    case Kind::Transport:
    case Kind::Maintenance:
    case Kind::RateLimited:
    case Kind::Locked:
        return true;
    case Kind::Http:
        return m_status >= 500;
    default:
        return false;
    }
}

const char *NetworkError::what() const noexcept
{
    m_what = description().toUtf8();
    return m_what.constData();
}

QString NetworkError::serverMessage(const QByteArray &body)
{
    const auto head = QString::fromUtf8(body.left(4096));
    const auto start = head.indexOf(u"<s:message>");
    if (start < 0)
        return {};
    const auto end = head.indexOf(u"</s:message>", start);
    if (end < 0)
        return {};
    return head.mid(start + 11, end - start - 11).trimmed();
}

std::optional<NetworkError> NetworkError::fromStatus(int status, const QByteArray &body)
{
    // Only 2xx is success: a 3xx that was not followed (another server, a redirect loop) or a 304 nobody asked for
    // means the request did not do what it was sent for. Callers that expect 304 (If-None-Match) check it first.
    if (status >= 200 && status < 300)
        return std::nullopt;
    const auto message = serverMessage(body);
    switch (status) {
    case 401:
        return NetworkError(Kind::Unauthorized, message, status);
    case 403:
        return NetworkError(Kind::Forbidden, message, status);
    case 404:
        return NetworkError(Kind::NotFound, message, status);
    case 405:
    case 409:
        return NetworkError(Kind::Conflict, message, status);
    case 412:
        return NetworkError(Kind::PreconditionFailed, message, status);
    case 423:
        return NetworkError(Kind::Locked, message, status);
    case 429:
        return NetworkError(Kind::RateLimited, message, status);
    case 503:
        return NetworkError(Kind::Maintenance, message, status);
    case 507:
        return NetworkError(Kind::InsufficientStorage, message, status);
    default:
        return NetworkError(Kind::Http, message, status);
    }
}

int NetworkError::parseRetryAfter(const QByteArray &header)
{
    const QByteArray value = header.trimmed();
    if (value.isEmpty())
        return 0;
    constexpr qint64 day = 24 * 3600;
    bool ok = false;
    const qint64 seconds = value.toLongLong(&ok);
    if (ok)
        return int(std::clamp<qint64>(seconds, 0, day));
    // An HTTP date (always GMT): "Wed, 21 Oct 2026 07:28:00 GMT".
    QDateTime date =
        QLocale::c().toDateTime(QString::fromLatin1(value), QStringLiteral("ddd, dd MMM yyyy hh:mm:ss 'GMT'"));
    if (!date.isValid())
        return 0;
    date.setTimeZone(QTimeZone::UTC);
    return int(std::clamp<qint64>(QDateTime::currentDateTimeUtc().secsTo(date), 0, day));
}

// MARK: - TrustStore

TrustStore &TrustStore::instance()
{
    static TrustStore store;
    return store;
}

void TrustStore::setStoragePath(const QString &path)
{
    QMutexLocker lock(&m_mutex);
    m_path = path;
    load();
}

void TrustStore::load()
{
    m_trusted.clear();
    QFile file(m_path);
    if (!file.open(QIODevice::ReadOnly))
        return;
    const auto json = QJsonDocument::fromJson(file.readAll()).object();
    for (auto it = json.begin(); it != json.end(); ++it)
        m_trusted.insert(it.key(), QByteArray::fromBase64(it.value().toString().toLatin1()));
}

void TrustStore::save() const
{
    if (m_path.isEmpty())
        return;
    QJsonObject json;
    for (auto it = m_trusted.begin(); it != m_trusted.end(); ++it)
        json[it.key()] = QString::fromLatin1(it.value().toBase64());
    QDir().mkpath(QFileInfo(m_path).absolutePath());
    QSaveFile file(m_path);
    if (file.open(QIODevice::WriteOnly)) {
        // User-only before anything is written (the temporary file becomes the file).
        file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
        file.write(QJsonDocument(json).toJson());
        file.commit();
    }
}

bool TrustStore::isTrusted(const QString &host, const QSslCertificate &certificate) const
{
    QMutexLocker lock(&m_mutex);
    const auto it = m_trusted.constFind(host.toLower());
    return it != m_trusted.cend() && *it == certificate.toDer();
}

void TrustStore::trust(const QString &host, const QSslCertificate &certificate)
{
    QMutexLocker lock(&m_mutex);
    m_trusted.insert(host.toLower(), certificate.toDer());
    save();
}

void TrustStore::forget(const QString &host)
{
    QMutexLocker lock(&m_mutex);
    m_trusted.remove(host.toLower());
    save();
}

std::optional<QSslCertificate> TrustStore::trustedCertificate(const QString &host) const
{
    QMutexLocker lock(&m_mutex);
    const auto it = m_trusted.constFind(host.toLower());
    if (it == m_trusted.cend())
        return std::nullopt;
    return QSslCertificate(*it, QSsl::Der);
}

// MARK: - HttpClient

namespace {
/// Stores no cookies: requests authenticate with the app password (Basic auth) and need none, and one client per thread
/// serves every account, so a cookie from one server's session must never ride along with another account's request.
class NoCookieJar : public QNetworkCookieJar
{
public:
    using QNetworkCookieJar::QNetworkCookieJar;
    QList<QNetworkCookie> cookiesForUrl(const QUrl &) const override { return {}; }
    bool setCookiesFromUrl(const QList<QNetworkCookie> &, const QUrl &) override { return false; }
    bool insertCookie(const QNetworkCookie &) override { return false; }
    bool updateCookie(const QNetworkCookie &) override { return false; }
};

std::atomic<bool> shuttingDown{false};

/// Whether the work a token stands for should stop: its caller cancelled it, or the app is quitting.
bool stopped(const CancelTokenPtr &cancel)
{
    if (cancel && cancel->isCancelled())
        return true;
    return shuttingDown.load(std::memory_order_relaxed) && !(cancel && cancel->outlivesShutdown());
}

int defaultPort(const QUrl &url)
{
    const auto scheme = url.scheme().toLower();
    return url.port(scheme == u"https" ? 443 : scheme == u"http" ? 80 : -1);
}
} // namespace

bool HttpClient::isSameOrigin(const QUrl &a, const QUrl &b)
{
    return !a.host().isEmpty() && a.scheme().compare(b.scheme(), Qt::CaseInsensitive) == 0 &&
           a.host().compare(b.host(), Qt::CaseInsensitive) == 0 && defaultPort(a) == defaultPort(b);
}

void HttpClient::beginShutdown()
{
    shuttingDown.store(true);
}

bool HttpClient::isShuttingDown()
{
    return shuttingDown.load();
}

void HttpClient::resetShutdown()
{
    shuttingDown.store(false);
}

HttpClient &HttpClient::forCurrentThread()
{
    static QThreadStorage<HttpClient *> storage;
    if (!storage.hasLocalData())
        storage.setLocalData(new HttpClient);
    return *storage.localData();
}

HttpClient::HttpClient(QObject *parent)
    : QObject(parent)
    , m_manager(new QNetworkAccessManager(this))
{
    // Redirects are followed only within the same scheme, host and port (see `start`): requests carry the app password
    // in their Authorization header, which Qt would send to wherever a redirect leads.
    m_manager->setRedirectPolicy(QNetworkRequest::UserVerifiedRedirectPolicy);
    m_manager->setCookieJar(new NoCookieJar(m_manager));
    m_manager->setAutoDeleteReplies(false);
    m_manager->setTransferTimeout(0);
    connect(m_manager, &QNetworkAccessManager::sslErrors, this, [](QNetworkReply *reply, const QList<QSslError> &errors) {
        // Accept only the leaf certificate the user trusted for this host; everything else fails the request.
        const auto chain = reply->sslConfiguration().peerCertificateChain();
        if (!chain.isEmpty() && TrustStore::instance().isTrusted(reply->url().host(), chain.first())) {
            reply->ignoreSslErrors(errors);
            return;
        }
        reply->setProperty("ncpUntrusted", true);
        if (!chain.isEmpty())
            reply->setProperty("ncpCertificate", chain.first().toDer());
    });
}

HttpClient::~HttpClient() = default;

QNetworkReply *HttpClient::start(const Request &request)
{
    QNetworkRequest req(request.url);
    for (const auto &[name, value] : request.headers)
        req.setRawHeader(name, value);
    req.setTransferTimeout(request.timeoutMs);
    req.setAttribute(QNetworkRequest::Http2AllowedAttribute, true);
    req.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    req.setAttribute(QNetworkRequest::CacheSaveControlAttribute, false);
    QNetworkReply *reply = nullptr;
    if (request.bodyDevice)
        reply = m_manager->sendCustomRequest(req, request.method, request.bodyDevice);
    else if (request.method == "GET")
        reply = m_manager->get(req);
    else if (request.method == "HEAD")
        reply = m_manager->head(req);
    else
        reply = m_manager->sendCustomRequest(req, request.method, request.body);
    const QUrl origin = request.url;
    connect(reply, &QNetworkReply::redirected, reply, [reply, origin](const QUrl &target) {
        const QUrl resolved = reply->url().resolved(target);
        if (isSameOrigin(origin, resolved)) {
            Q_EMIT reply->redirectAllowed();
            return;
        }
        qCWarning(lcHttp) << "refused a redirect to another server:" << resolved.host();
        reply->setProperty("ncpRedirectRefused", resolved.toString(QUrl::RemoveUserInfo | QUrl::RemoveQuery));
        reply->setProperty("ncpRedirectStatus", reply->attribute(QNetworkRequest::HttpStatusCodeAttribute));
        reply->abort();
    });
    return reply;
}

std::optional<NetworkError> HttpClient::transportError(QNetworkReply *reply)
{
    if (const auto refused = reply->property("ncpRedirectRefused").toString(); !refused.isEmpty()) {
        const int status = reply->property("ncpRedirectStatus").toInt();
        NetworkError e(
            NetworkError::Kind::Http,
            QCoreApplication::translate("NetworkError", "The server redirected the request to another address (%1)")
                .arg(QUrl(refused).host()),
            status > 0 ? status : 302);
        e.host = reply->url().host();
        return e;
    }
    const auto error = reply->error();
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status > 0)
        return std::nullopt; // an HTTP answer, even an error status
    if (error == QNetworkReply::NoError)
        return std::nullopt;
    if (reply->property("ncpUntrusted").toBool()) {
        NetworkError e(NetworkError::Kind::UntrustedCertificate);
        e.host = reply->url().host();
        const auto der = reply->property("ncpCertificate").toByteArray();
        if (!der.isEmpty())
            e.certificate = QSslCertificate(der, QSsl::Der);
        return e;
    }
    switch (error) {
    case QNetworkReply::OperationCanceledError:
        return NetworkError(NetworkError::Kind::Cancelled);
    case QNetworkReply::TimeoutError:
        return NetworkError(NetworkError::Kind::TimedOut);
    case QNetworkReply::HostNotFoundError:
    case QNetworkReply::NetworkSessionFailedError:
    case QNetworkReply::TemporaryNetworkFailureError:
    case QNetworkReply::UnknownNetworkError:
        return NetworkError(NetworkError::Kind::Offline, reply->errorString());
    case QNetworkReply::SslHandshakeFailedError: {
        NetworkError e(NetworkError::Kind::Transport, reply->errorString());
        e.host = reply->url().host();
        return e;
    }
    default:
        return NetworkError(NetworkError::Kind::Transport, reply->errorString());
    }
}

Response HttpClient::responseFrom(QNetworkReply *reply)
{
    Response response;
    response.status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    response.url = reply->url();
    for (const auto &[name, value] : reply->rawHeaderPairs())
        response.headers.insert(name.toLower(), value);
    return response;
}

void HttpClient::throwIfError(const Response &response)
{
    if (auto error = NetworkError::fromStatus(response.status, response.data)) {
        error->retryAfter = NetworkError::parseRetryAfter(response.header("retry-after"));
        throw *error;
    }
}

Response HttpClient::send(const Request &request, const CancelTokenPtr &cancel)
{
    int attempt = 1;
    constexpr int maxAttempts = 4;
    while (true) {
        // Seconds the server asked to wait before the next attempt (`Retry-After` of a 429 or 503, SPEC §4.2).
        int asked = 0;
        try {
            Response response = sendOnce(request, cancel);
            const bool retryable = response.status == 408 || response.status == 429 || response.status == 502 ||
                                   response.status == 503 || response.status == 504;
            if (!request.retry || !retryable || attempt >= maxAttempts || request.bodyDevice)
                return response;
            asked = NetworkError::parseRetryAfter(response.header("retry-after"));
            // Longer than a caller should be kept waiting here: no attempt before the server's time either. The
            // caller gets the answer (and with `throwIfError` the error with `retryAfter`) and comes back later.
            if (asked > maxRetryAfterWait)
                return response;
        } catch (const NetworkError &error) {
            const bool retryable = error.kind() == NetworkError::Kind::TimedOut ||
                                   error.kind() == NetworkError::Kind::Offline ||
                                   error.kind() == NetworkError::Kind::Transport;
            if (!request.retry || !retryable || attempt >= maxAttempts || request.bodyDevice)
                throw;
        }
        // Back off 1, 2, 4 s, or as long as the server asked for when that is longer; stays cancellable.
        const int delayMs = std::max(int(1000 * std::pow(2, attempt - 1)), asked * 1000);
        QEventLoop loop;
        // Precise: a coarse timer may fire 5 % early, before the time the server named.
        QTimer::singleShot(delayMs, Qt::PreciseTimer, &loop, &QEventLoop::quit);
        QTimer poll;
        connect(&poll, &QTimer::timeout, &loop, [&] {
            if (stopped(cancel))
                loop.quit();
        });
        poll.start(100);
        loop.exec();
        if (stopped(cancel))
            throw NetworkError(NetworkError::Kind::Cancelled);
        ++attempt;
    }
}

Response HttpClient::sendOnce(const Request &request, const CancelTokenPtr &cancel)
{
    if (stopped(cancel))
        throw NetworkError(NetworkError::Kind::Cancelled);
    std::unique_ptr<QNetworkReply> reply(start(request));
    std::unique_ptr<QSaveFile> file;
    QByteArray data;
    if (!request.downloadTo.isEmpty()) {
        QDir().mkpath(QFileInfo(request.downloadTo).absolutePath());
        file = std::make_unique<QSaveFile>(request.downloadTo);
        // This computer's fault (no room, no permission), not the connection's: not tried again by `send`.
        if (!file->open(QIODevice::WriteOnly))
            throw NetworkError(NetworkError::Kind::LocalFile,
                               QCoreApplication::translate("NetworkError", "The file could not be written: %1")
                                   .arg(file->errorString()));
    }
    QEventLoop loop;
    // media-finish: file downloads (offline files, renditions) keep to the download bandwidth limit (SPEC §7.17.2): a
    // small read buffer and reads no faster than the limiter allows make TCP slow the server down.
    QTimer drain;
    drain.setSingleShot(true);
    const bool throttle = file && Bandwidth::download().isLimited();
    bool truncated = false;
    if (throttle)
        reply->setReadBufferSize(64 * 1024);
    const auto pull = [&] {
        while (reply->bytesAvailable() > 0) {
            const qint64 granted = Bandwidth::download().grant(reply->bytesAvailable());
            if (granted <= 0) {
                drain.start(int(std::clamp<qint64>(Bandwidth::download().waitMs(), 1, 100)));
                return;
            }
            file->write(reply->read(granted));
        }
    };
    connect(&drain, &QTimer::timeout, &loop, pull);
    connect(reply.get(), &QNetworkReply::readyRead, &loop, [&] {
        if (throttle) {
            if (!drain.isActive())
                pull();
            return;
        }
        const auto chunk = reply->readAll();
        if (file) {
            file->write(chunk);
        } else {
            data += chunk;
            if (request.maxBytes > 0 && data.size() > request.maxBytes && !truncated) {
                truncated = true;
                reply->abort();
            }
        }
    });
    connect(reply.get(), &QNetworkReply::finished, &loop, &QEventLoop::quit);
    // The caller's cancel, or the app quitting (also for callers without a token). The loop is left at once: an
    // aborted reply reports `finished` through the event loop, which is one more thing that could fail to come.
    QTimer poll;
    connect(&poll, &QTimer::timeout, &loop, [&] {
        if (stopped(cancel)) {
            reply->abort();
            loop.quit();
        }
    });
    poll.start(100);
    // Watchdog: Qt's transfer timeout has been seen not to fire when a tunnel died mid-request (the HTTP thread spun
    // and the request never finished). No data and no progress for the timeout plus 15 s ends the request here.
    bool stalled = false;
    QTimer watchdog;
    watchdog.setSingleShot(true);
    if (request.timeoutMs > 0) {
        watchdog.setInterval(request.timeoutMs + 15'000);
        const auto alive = [&watchdog] { watchdog.start(); };
        connect(reply.get(), &QNetworkReply::readyRead, &watchdog, alive);
        connect(reply.get(), &QNetworkReply::downloadProgress, &watchdog, alive);
        connect(reply.get(), &QNetworkReply::uploadProgress, &watchdog, alive);
        connect(&watchdog, &QTimer::timeout, &loop, [&] {
            stalled = true;
            reply->abort();
            loop.quit();
        });
        watchdog.start();
    }
    if (!reply->isFinished())
        loop.exec();
    watchdog.stop();
    drain.stop();
    if (stalled)
        throw NetworkError(NetworkError::Kind::TimedOut);
    const auto rest = reply->isOpen() ? reply->readAll() : QByteArray(); // closed after an abort (refused redirect)
    if (file)
        file->write(rest);
    else
        data += rest;
    if (stopped(cancel))
        throw NetworkError(NetworkError::Kind::Cancelled);
    if (truncated) {
        // Stopped here (an abort, not a transport failure): what came so far, marked as incomplete.
        Response response = responseFrom(reply.get());
        response.data = std::move(data);
        response.truncated = true;
        return response;
    }
    if (auto error = transportError(reply.get()))
        throw *error;
    Response response = responseFrom(reply.get());
    if (file) {
        if (response.isSuccess())
            file->commit();
        else
            file->cancelWriting();
    }
    response.data = std::move(data);
    return response;
}

} // namespace ncp::net
