// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// One account's connection (URLs, credentials, user agent) and the DAV/OCS clients on top of `HttpClient`.
// The clients are blocking and meant for worker threads. Ported from photos-apple: ServerConnection.swift,
// DAV/DAVClient.swift, OCS/OCSClient.swift.

#pragma once

#include "Dav.h"
#include "Http.h"

#include <QJsonValue>
#include <QUrlQuery>

namespace ncp::net {

QString userAgent();

struct ServerConnection
{
    QUrl serverUrl;
    QString userId;
    QString loginName;
    QString appPassword;

    ServerConnection() = default;
    ServerConnection(const QUrl &server, QString user, QString login, QString password);

    QByteArray authorizationHeader() const;
    /// Authorization, User-Agent and `OCS-APIRequest: true`.
    QList<std::pair<QByteArray, QByteArray>> standardHeaders() const;

    /// A URL below the server root; `relative` is split at `/` and each segment percent-encoded.
    QUrl url(const QString &relative, const QUrlQuery &query = {}) const;
    QUrl davUrl(const QString &path) const;
    QUrl filesUrl(const QString &userPath) const;
    /// The original of a media item: a path in the user's files (`/…`) or a path below the DAV root.
    QUrl originalUrl(const QString &path) const { return path.startsWith(u'/') ? filesUrl(path) : davUrl(path); }
    /// `/files/<uid>/<path>` (a SEARCH scope).
    QString filesHref(const QString &userPath) const;
    /// The user path of a decoded href in the files tree; nothing for other trees.
    std::optional<QString> userPath(const QString &href) const;

    static QUrl normalized(const QUrl &url);
    static QString encodeSegment(const QString &segment);
};

class OcsClient
{
public:
    explicit OcsClient(ServerConnection connection, CancelTokenPtr cancel = {});
    const ServerConnection &connection() const { return m_connection; }

    /// OCS request returning `ocs.data`. Throws `NetworkError`.
    QJsonValue request(const QByteArray &method, const QString &path, const QUrlQuery &query = {},
                       const QList<std::pair<QString, QString>> &form = {}) const;
    Response raw(const QByteArray &method, const QString &path, const QUrlQuery &query = {},
                 const QList<std::pair<QString, QString>> &form = {}) const;
    static QByteArray formEncode(const QList<std::pair<QString, QString>> &fields);

private:
    ServerConnection m_connection;
    CancelTokenPtr m_cancel;
};

class DavClient
{
public:
    explicit DavClient(ServerConnection connection, CancelTokenPtr cancel = {});
    const ServerConnection &connection() const { return m_connection; }
    const CancelTokenPtr &cancelToken() const { return m_cancel; }

    std::vector<dav::Resource> propfind(const QUrl &url, int depth, const QList<dav::QName> &properties,
                                        int timeoutMs = 60'000) const;
    std::vector<dav::Resource> search(const dav::Search &search, int timeoutMs = 120'000) const;
    std::vector<dav::Resource> report(const QUrl &url, const QByteArray &body) const;
    void proppatch(const QUrl &url, const QList<std::pair<dav::QName, dav::PropValue>> &set,
                   const QList<dav::QName> &remove = {}) const;
    void mkcol(const QUrl &url) const;
    /// Creates a folder and its missing parents (path relative to the user root).
    void mkcolRecursive(const QString &userPath) const;
    void remove(const QUrl &url, const QString &ifMatch = {}) const;
    void move(const QUrl &from, const QUrl &to, bool overwrite = false, const QString &ifMatch = {}) const;
    void copy(const QUrl &from, const QUrl &to, bool overwrite = false) const;
    Response get(const QUrl &url, const QList<std::pair<QByteArray, QByteArray>> &headers = {}) const;
    Response download(const QUrl &url, const QString &file) const;
    Response send(Request request) const;

private:
    Request make(const QByteArray &method, const QUrl &url) const;
    ServerConnection m_connection;
    CancelTokenPtr m_cancel;
};

} // namespace ncp::net
