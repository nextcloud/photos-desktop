// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Client.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QSysInfo>

using namespace Qt::StringLiterals;

namespace ncp::net {

QString userAgent()
{
#if defined(Q_OS_WIN)
    const auto platform = u"Windows"_s;
#elif defined(Q_OS_MACOS)
    const auto platform = u"macOS"_s;
#else
    const auto platform = u"Linux"_s;
#endif
    return u"Mozilla/5.0 ("_s + platform + u") Nextcloud-Photos-Desktop/"_s + QStringLiteral(NCP_VERSION);
}

ServerConnection::ServerConnection(const QUrl &server, QString user, QString login, QString password)
    : serverUrl(normalized(server))
    , userId(std::move(user))
    , loginName(std::move(login))
    , appPassword(std::move(password))
{
}

QByteArray ServerConnection::authorizationHeader() const
{
    return "Basic " + (loginName + u':' + appPassword).toUtf8().toBase64();
}

QList<std::pair<QByteArray, QByteArray>> ServerConnection::standardHeaders() const
{
    return {{"Authorization", authorizationHeader()}, {"User-Agent", userAgent().toUtf8()}, {"OCS-APIRequest", "true"}};
}

QString ServerConnection::encodeSegment(const QString &segment)
{
    // Everything but unreserved characters (and a few sub-delims the server accepts) is encoded.
    return QString::fromLatin1(QUrl::toPercentEncoding(segment, "-._~"));
}

QUrl ServerConnection::url(const QString &relative, const QUrlQuery &query) const
{
    QString base = QString::fromLatin1(serverUrl.toEncoded(QUrl::RemoveQuery | QUrl::RemoveFragment));
    while (base.endsWith(u'/'))
        base.chop(1);
    QStringList segments;
    for (const auto &segment : relative.split(u'/', Qt::SkipEmptyParts))
        segments.append(encodeSegment(segment));
    QString encoded = base + u'/' + segments.join(u'/');
    if (relative.endsWith(u'/') && !segments.isEmpty())
        encoded += u'/';
    QUrl url = QUrl::fromEncoded(encoded.toLatin1(), QUrl::StrictMode);
    if (!query.isEmpty())
        url.setQuery(query);
    return url;
}

QUrl ServerConnection::davUrl(const QString &path) const
{
    QString clean = path;
    while (clean.startsWith(u'/'))
        clean.remove(0, 1);
    return url(u"remote.php/dav/"_s + clean);
}

QUrl ServerConnection::filesUrl(const QString &userPath) const
{
    return davUrl(u"files/"_s + userId + u'/' + userPath);
}

QString ServerConnection::filesHref(const QString &userPath) const
{
    QString clean = userPath.startsWith(u'/') ? userPath : u'/' + userPath;
    if (clean == u"/")
        clean.clear();
    return u"/files/"_s + userId + clean;
}

std::optional<QString> ServerConnection::userPath(const QString &href) const
{
    QString base = serverUrl.path();
    while (base.endsWith(u'/'))
        base.chop(1);
    const QString prefix = base + u"/remote.php/dav/files/"_s + userId;
    if (!href.startsWith(prefix))
        return std::nullopt;
    QString rest = href.mid(prefix.size());
    if (!rest.isEmpty() && !rest.startsWith(u'/'))
        return std::nullopt; // another user whose id starts with ours
    if (rest.endsWith(u'/') && rest.size() > 1)
        rest.chop(1);
    return rest.isEmpty() ? u"/"_s : rest;
}

QUrl ServerConnection::normalized(const QUrl &url)
{
    QString string = url.toString();
    while (string.endsWith(u'/'))
        string.chop(1);
    for (const auto &suffix : {u"/index.php"_s, u"/status.php"_s}) {
        if (string.endsWith(suffix))
            string.chop(suffix.size());
    }
    return QUrl(string);
}

// MARK: - OCS

OcsClient::OcsClient(ServerConnection connection, CancelTokenPtr cancel)
    : m_connection(std::move(connection))
    , m_cancel(std::move(cancel))
{
}

QByteArray OcsClient::formEncode(const QList<std::pair<QString, QString>> &fields)
{
    QByteArray body;
    for (const auto &[key, value] : fields) {
        if (!body.isEmpty())
            body += '&';
        body += QUrl::toPercentEncoding(key) + '=' + QUrl::toPercentEncoding(value);
    }
    return body;
}

Response OcsClient::raw(const QByteArray &method, const QString &path, const QUrlQuery &query,
                        const QList<std::pair<QString, QString>> &form) const
{
    Request request;
    request.method = method;
    QUrlQuery q = query;
    q.addQueryItem(u"format"_s, u"json"_s);
    request.url = m_connection.url(path, q);
    request.headers = m_connection.standardHeaders();
    request.header("Accept", "application/json");
    if (!form.isEmpty()) {
        request.header("Content-Type", "application/x-www-form-urlencoded");
        request.body = formEncode(form);
    }
    return HttpClient::forCurrentThread().send(request, m_cancel);
}

QJsonValue OcsClient::request(const QByteArray &method, const QString &path, const QUrlQuery &query,
                              const QList<std::pair<QString, QString>> &form) const
{
    const auto response = raw(method, path, query, form);
    const auto doc = QJsonDocument::fromJson(response.data);
    const auto ocs = doc.object().value(u"ocs").toObject();
    const auto meta = ocs.value(u"meta").toObject();
    if (!response.isSuccess()) {
        if (response.status == 404 || response.status == 401 || response.status == 403 || response.status == 503 ||
            response.status == 429 || doc.isNull())
            HttpClient::throwIfError(response);
        throw NetworkError(NetworkError::Kind::Ocs, meta.value(u"message").toString(),
                           meta.value(u"statuscode").toInt(response.status));
    }
    if (ocs.isEmpty())
        throw NetworkError(NetworkError::Kind::InvalidResponse, path);
    const int code = meta.value(u"statuscode").toInt(200);
    if (code != 100 && code != 200)
        throw NetworkError(NetworkError::Kind::Ocs, meta.value(u"message").toString(), code);
    return ocs.value(u"data");
}

// MARK: - DAV

DavClient::DavClient(ServerConnection connection, CancelTokenPtr cancel)
    : m_connection(std::move(connection))
    , m_cancel(std::move(cancel))
{
}

Request DavClient::make(const QByteArray &method, const QUrl &url) const
{
    Request request;
    request.method = method;
    request.url = url;
    request.headers = m_connection.standardHeaders();
    return request;
}

Response DavClient::send(Request request) const
{
    if (request.headers.isEmpty())
        request.headers = m_connection.standardHeaders();
    return HttpClient::forCurrentThread().send(request, m_cancel);
}

static std::vector<dav::Resource> multistatus(const Response &response, const QString &what)
{
    HttpClient::throwIfError(response);
    auto resources = dav::parseMultiStatus(response.data);
    if (!resources)
        throw NetworkError(NetworkError::Kind::InvalidResponse, what);
    return std::move(*resources);
}

std::vector<dav::Resource> DavClient::propfind(const QUrl &url, int depth, const QList<dav::QName> &properties,
                                               int timeoutMs) const
{
    auto request = make("PROPFIND", url);
    request.header("Depth", QByteArray::number(depth));
    request.header("Content-Type", "application/xml; charset=utf-8");
    request.body = dav::propfindBody(properties);
    request.timeoutMs = timeoutMs;
    request.retry = true;
    return multistatus(send(request), QStringLiteral("PROPFIND"));
}

std::vector<dav::Resource> DavClient::search(const dav::Search &search, int timeoutMs) const
{
    auto request = make("SEARCH", m_connection.url(u"remote.php/dav/"_s));
    request.header("Content-Type", "text/xml; charset=utf-8");
    request.body = search.body();
    request.timeoutMs = timeoutMs;
    request.retry = true;
    return multistatus(send(request), QStringLiteral("SEARCH"));
}

std::vector<dav::Resource> DavClient::report(const QUrl &url, const QByteArray &body) const
{
    auto request = make("REPORT", url);
    request.header("Content-Type", "application/xml; charset=utf-8");
    request.body = body;
    request.retry = true;
    return multistatus(send(request), QStringLiteral("REPORT"));
}

void DavClient::proppatch(const QUrl &url, const QList<std::pair<dav::QName, dav::PropValue>> &set,
                          const QList<dav::QName> &remove) const
{
    auto request = make("PROPPATCH", url);
    request.header("Content-Type", "application/xml; charset=utf-8");
    request.body = dav::proppatchBody(set, remove);
    const auto response = send(request);
    HttpClient::throwIfError(response);
    // A 207 can still carry a failed propstat.
    if (response.status == 207) {
        if (const auto resources = dav::parseMultiStatus(response.data)) {
            for (const auto &resource : *resources) {
                if (!resource.missing.isEmpty())
                    throw NetworkError(NetworkError::Kind::Forbidden, QStringLiteral("PROPPATCH"), 403);
            }
        }
    }
}

void DavClient::mkcol(const QUrl &url) const
{
    HttpClient::throwIfError(send(make("MKCOL", url)));
}

void DavClient::mkcolRecursive(const QString &userPath) const
{
    QString current;
    for (const auto &segment : userPath.split(u'/', Qt::SkipEmptyParts)) {
        current += u'/' + segment;
        const auto response = send(make("MKCOL", m_connection.filesUrl(current)));
        // 405: exists already.
        if (!response.isSuccess() && response.status != 405)
            HttpClient::throwIfError(response);
    }
}

void DavClient::remove(const QUrl &url, const QString &ifMatch) const
{
    auto request = make("DELETE", url);
    if (!ifMatch.isEmpty())
        request.header("If-Match", '"' + ifMatch.toUtf8() + '"');
    HttpClient::throwIfError(send(request));
}

void DavClient::move(const QUrl &from, const QUrl &to, bool overwrite, const QString &ifMatch) const
{
    auto request = make("MOVE", from);
    request.header("Destination", to.toEncoded());
    request.header("Overwrite", overwrite ? "T" : "F");
    if (!ifMatch.isEmpty())
        request.header("If-Match", '"' + ifMatch.toUtf8() + '"');
    HttpClient::throwIfError(send(request));
}

void DavClient::copy(const QUrl &from, const QUrl &to, bool overwrite) const
{
    auto request = make("COPY", from);
    request.header("Destination", to.toEncoded());
    request.header("Overwrite", overwrite ? "T" : "F");
    HttpClient::throwIfError(send(request));
}

Response DavClient::get(const QUrl &url, const QList<std::pair<QByteArray, QByteArray>> &headers) const
{
    auto request = make("GET", url);
    request.headers += headers;
    request.retry = true;
    const auto response = send(request);
    HttpClient::throwIfError(response);
    return response;
}

Response DavClient::download(const QUrl &url, const QString &file) const
{
    auto request = make("GET", url);
    request.downloadTo = file;
    request.timeoutMs = 120'000;
    request.retry = true;
    const auto response = send(request);
    HttpClient::throwIfError(response);
    return response;
}

} // namespace ncp::net
