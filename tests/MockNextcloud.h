// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Just enough of a Nextcloud server for the sync engine, the outbox, offline files and the label sync, in-process
// (QTcpServer on the test's thread; the blocking clients run a local event loop, so they are served on the same
// thread): files below /remote.php/dav/files/<user> (GET, PROPFIND depth 0/1, SEARCH with the conditions the app sends,
// DELETE and MOVE with If-Match and Overwrite, MKCOL, PROPPATCH of the favourite flag), albums below
// /remote.php/dav/photos (COPY into, MOVE = rename, DELETE, MKCOL, PROPFIND), the Photos user config (PUT), system tags
// (PROPFIND of the tags in use, REPORT of a tag's files). `intercept` answers a request with another status (423,
// 503, …) before it is handled; `before` sees each request first (to change the server's state, or the app's, while a
// client waits for the answer).

#pragma once

#include "net/Dav.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QMap>
#include <QSet>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimeZone>
#include <QUrl>

#include <algorithm>
#include <functional>
#include <optional>

namespace ncp::test {

using namespace Qt::StringLiterals;

class MockNextcloud : public QObject
{
public:
    struct Entry
    {
        qint64 fileId = 0;
        QString etag;
        bool folder = false;
        QString mime = u"image/jpeg"_s;
        bool favorite = false;
        double modified = 0;
        double captured = 0;
        double uploaded = 0;
    };
    struct Seen
    {
        QByteArray method;
        QString path; // decoded, below /remote.php/dav or the server root, without a trailing slash
        QMap<QByteArray, QByteArray> headers;
        QByteArray body;
    };
    struct Tag
    {
        qint64 id = 0;
        QString name;
        QSet<qint64> members;
    };

    QString user = u"alice"_s;
    QMap<QString, Entry> files;          // user paths ("/Photos/a.jpg"); "/" exists
    QMap<QString, QSet<QString>> albums; // album name → child names
    QMap<QString, QString> config;       // the Photos user config written
    QList<Tag> tags;
    /// OCS answers by path ("/ocs/v2.php/cloud/user" → `ocs.data`); `enableLogin()` fills in what a login asks for.
    QMap<QString, QJsonValue> ocs;
    QList<Seen> requests;
    std::function<std::optional<int>(const Seen &)> intercept;
    std::function<void(const Seen &)> before;
    qint64 nextId = 1000;

    MockNextcloud()
    {
        m_server.listen(QHostAddress::LocalHost);
        connect(&m_server, &QTcpServer::newConnection, this, [this] {
            while (auto *socket = m_server.nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, this, [this, socket] { read(socket); });
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            }
        });
        files.insert(u"/"_s, folderEntry());
    }

    QUrl url() const { return QUrl(u"http://127.0.0.1:%1"_s.arg(m_server.serverPort())); }

    /// What the app asks when it signs in and looks at the server (the user's profile, the capabilities, the Photos
    /// home on DAV), so a whole app can be run against this server, not only single engines.
    void enableLogin()
    {
        ocs.insert(u"/ocs/v2.php/cloud/user"_s,
                   QJsonObject{{u"id"_s, user}, {u"displayname"_s, u"Alice Test"_s}, {u"email"_s, QString()}});
        ocs.insert(
            u"/ocs/v2.php/cloud/capabilities"_s,
            QJsonObject{{u"version"_s, QJsonObject{{u"major"_s, 31}, {u"minor"_s, 0}, {u"string"_s, u"31.0.0"_s}}},
                        {u"capabilities"_s, QJsonObject{{u"core"_s, QJsonObject{{u"pollinterval"_s, 60}}}}}});
        m_photosHome = true;
    }

    // State
    Entry &addFolder(const QString &path)
    {
        const QString parent = parentOf(path);
        if (!files.contains(parent))
            addFolder(parent);
        return files.insert(path, folderEntry()).value();
    }
    Entry &addFile(const QString &path, qint64 fileId, double captured, double modified = 0)
    {
        const QString parent = parentOf(path);
        if (!files.contains(parent))
            addFolder(parent);
        Entry entry;
        entry.fileId = fileId;
        entry.etag = u"e%1-%2"_s.arg(fileId).arg(++m_etags);
        entry.captured = captured;
        entry.modified = modified > 0 ? modified : captured;
        return files.insert(path, entry).value();
    }
    /// A change of the file's content: another ETag, a later modification time.
    void touch(const QString &path, double modified)
    {
        Entry &entry = files[path];
        entry.etag = u"e%1-%2"_s.arg(entry.fileId).arg(++m_etags);
        entry.modified = modified;
    }
    std::optional<QString> pathOf(qint64 fileId) const
    {
        for (auto it = files.cbegin(); it != files.cend(); ++it) {
            if (it->fileId == fileId)
                return it.key();
        }
        return std::nullopt;
    }
    int count(const QByteArray &method, const QString &contains = {}) const
    {
        return int(std::count_if(requests.begin(), requests.end(),
                                 [&](const Seen &s) { return s.method == method && s.path.contains(contains); }));
    }
    /// The recursive ETag of a folder (changes with anything below it).
    QString folderETag(const QString &path) const
    {
        QCryptographicHash hash(QCryptographicHash::Sha1);
        hash.addData(path.toUtf8());
        for (auto it = files.cbegin(); it != files.cend(); ++it) {
            if (isBelow(it.key(), path))
                hash.addData((it.key() + u'|' + it->etag).toUtf8());
        }
        return QString::fromLatin1(hash.result().toHex().left(16));
    }

    static QString parentOf(const QString &path)
    {
        const auto slash = path.lastIndexOf(u'/');
        return slash <= 0 ? u"/"_s : path.left(slash);
    }
    static bool isBelow(const QString &path, const QString &folder)
    {
        return folder == u"/" ? path != u"/" : path.startsWith(folder + u'/');
    }

private:
    Entry folderEntry() { return {nextId++, {}, true, {}, false, 0, 0, 0}; }

    void read(QTcpSocket *socket)
    {
        QByteArray &buffer = m_buffers[socket];
        buffer += socket->readAll();
        for (;;) {
            const qsizetype end = buffer.indexOf("\r\n\r\n");
            if (end < 0)
                return;
            const QList<QByteArray> lines = buffer.left(end).split('\n');
            QMap<QByteArray, QByteArray> headers;
            for (qsizetype i = 1; i < lines.size(); ++i) {
                const QByteArray line = lines[i].trimmed();
                const qsizetype colon = line.indexOf(':');
                if (colon > 0)
                    headers.insert(line.left(colon).trimmed().toLower(), line.mid(colon + 1).trimmed());
            }
            const qint64 length = headers.value("content-length", "0").toLongLong();
            if (buffer.size() < end + 4 + length)
                return;
            const QList<QByteArray> requestLine = lines.first().trimmed().split(' ');
            Seen seen{requestLine.value(0), decodedPath(requestLine.value(1)), headers, buffer.mid(end + 4, length)};
            buffer.remove(0, end + 4 + length);
            requests.append(seen);
            if (before)
                before(seen);
            if (intercept) {
                if (const auto status = intercept(seen)) {
                    send(socket, *status);
                    continue;
                }
            }
            respond(socket, seen);
        }
    }

    static QString decodedPath(const QByteArray &target)
    {
        QString path = QUrl::fromPercentEncoding(QUrl(QString::fromUtf8(target)).path(QUrl::FullyEncoded).toUtf8());
        if (const auto dav = path.indexOf(u"/remote.php/dav/"_s); dav >= 0)
            path = path.mid(dav + 15); // keeps the slash
        while (path.contains(u"//"_s))
            path.replace(u"//"_s, u"/"_s);
        while (path.size() > 1 && path.endsWith(u'/'))
            path.chop(1);
        return path;
    }

    /// "/files/alice/Photos/a.jpg" → "/Photos/a.jpg"; nullopt outside the user's files.
    std::optional<QString> userPath(const QString &davPath) const
    {
        const QString prefix = u"/files/"_s + user;
        if (davPath == prefix)
            return u"/"_s;
        if (davPath.startsWith(prefix + u'/'))
            return davPath.mid(prefix.size());
        return std::nullopt;
    }
    std::optional<QString> userPathOfUrl(const QByteArray &url) const { return userPath(decodedPath(url)); }

    void send(QTcpSocket *socket, int status, const QByteArray &body = {}, const QByteArray &contentType = {})
    {
        QByteArray out = "HTTP/1.1 " + QByteArray::number(status) +
                         " X\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n";
        if (!contentType.isEmpty())
            out += "Content-Type: " + contentType + "\r\n";
        out += "\r\n" + body;
        socket->write(out);
        socket->flush();
    }
    void sendMultistatus(QTcpSocket *socket, const QByteArray &responses)
    {
        send(socket, 207,
             "<?xml version=\"1.0\"?><d:multistatus xmlns:d=\"DAV:\" xmlns:oc=\"http://owncloud.org/ns\" "
             "xmlns:nc=\"http://nextcloud.org/ns\">" +
                 responses + "</d:multistatus>",
             "application/xml; charset=utf-8");
    }

    static QByteArray httpDate(double seconds)
    {
        return QLocale::c()
            .toString(QDateTime::fromSecsSinceEpoch(qint64(seconds), QTimeZone::UTC),
                      u"ddd, dd MMM yyyy hh:mm:ss 'GMT'"_s)
            .toLatin1();
    }

    QByteArray fileResponse(const QString &path, const Entry &entry) const
    {
        QByteArray href = "/remote.php/dav/files/" + QUrl::toPercentEncoding(user) +
                          QUrl::toPercentEncoding(path == u"/" ? QString() : path, "/") + (entry.folder ? "/" : "");
        const QString etag = entry.folder ? folderETag(path) : entry.etag;
        QByteArray props = "<oc:fileid>" + QByteArray::number(entry.fileId) + "</oc:fileid><d:getetag>&quot;" +
                           etag.toUtf8() + "&quot;</d:getetag>";
        if (entry.folder) {
            props += "<d:resourcetype><d:collection/></d:resourcetype>";
        } else {
            props += "<d:resourcetype/><d:getcontenttype>" + entry.mime.toUtf8() + "</d:getcontenttype><oc:favorite>" +
                     (entry.favorite ? "1" : "0") + "</oc:favorite><d:getlastmodified>" + httpDate(entry.modified) +
                     "</d:getlastmodified><oc:size>10</oc:size>";
            if (entry.captured > 0)
                props += "<nc:metadata-photos-original_date_time>" + QByteArray::number(qint64(entry.captured)) +
                         "</nc:metadata-photos-original_date_time>";
            if (entry.uploaded > 0)
                props += "<nc:upload_time>" + QByteArray::number(qint64(entry.uploaded)) + "</nc:upload_time>";
        }
        return "<d:response><d:href>" + href + "</d:href><d:propstat><d:prop>" + props +
               "</d:prop><d:status>HTTP/1.1 200 OK</d:status></d:propstat></d:response>";
    }

    // MARK: SEARCH

    static std::optional<double> number(const QString &text)
    {
        bool ok = false;
        const double value = text.toDouble(&ok);
        if (ok)
            return value;
        const auto date = QDateTime::fromString(text, Qt::ISODate);
        if (date.isValid())
            return double(date.toSecsSinceEpoch());
        return std::nullopt;
    }

    QString valueOf(const QString &path, const Entry &entry, const QString &property) const
    {
        if (property == u"fileid")
            return QString::number(entry.fileId);
        if (property == u"getcontenttype")
            return entry.mime;
        if (property == u"favorite")
            return entry.favorite ? u"1"_s : u"0"_s;
        if (property == u"getlastmodified")
            return QString::number(qint64(entry.modified));
        if (property == u"upload_time")
            return QString::number(qint64(entry.uploaded));
        if (property == u"metadata-photos-original_date_time")
            return entry.captured > 0 ? QString::number(qint64(entry.captured)) : QString();
        if (property == u"displayname")
            return path.section(u'/', -1);
        if (property == u"size")
            return u"10"_s;
        return {};
    }

    bool matches(const dav::XmlNode &condition, const QString &path, const Entry &entry) const
    {
        const QString op = condition.name.name;
        if (op == u"and") {
            return std::all_of(condition.children.begin(), condition.children.end(),
                               [&](const dav::XmlNode &c) { return matches(c, path, entry); });
        }
        if (op == u"or") {
            return std::any_of(condition.children.begin(), condition.children.end(),
                               [&](const dav::XmlNode &c) { return matches(c, path, entry); });
        }
        if (op == u"not")
            return condition.children.empty() || !matches(condition.children.front(), path, entry);
        if (op == u"is-collection")
            return entry.folder;
        const auto *prop = condition.child(u"prop"_s);
        const auto *literal = condition.child(u"literal"_s);
        if (!prop || prop->children.empty() || !literal)
            return false;
        if (entry.folder)
            return false; // property conditions are about files here
        const QString value = valueOf(path, entry, prop->children.front().name.name);
        if (op == u"eq")
            return value == literal->value;
        if (op == u"like")
            return value.contains(QString(literal->value).remove(u'%'));
        const auto a = number(value), b = number(literal->value);
        if (!a || !b)
            return false;
        if (op == u"lt")
            return *a < *b;
        if (op == u"lte")
            return *a <= *b;
        if (op == u"gt")
            return *a > *b;
        if (op == u"gte")
            return *a >= *b;
        return false;
    }

    void search(QTcpSocket *socket, const Seen &seen)
    {
        const auto root = dav::parseXml(seen.body);
        const auto *basic = root ? root->child(u"basicsearch"_s) : nullptr;
        if (!basic)
            return send(socket, 400);
        QStringList scopes;
        if (const auto *from = basic->child(u"from"_s)) {
            for (const auto &scope : from->children) {
                if (const auto *href = scope.child(u"href"_s)) {
                    if (const auto path = userPath(decodedPath(href->value.toUtf8())))
                        scopes.append(*path);
                }
            }
        }
        const auto *where = basic->child(u"where"_s);
        const dav::XmlNode *condition = where && !where->children.empty() ? &where->children.front() : nullptr;
        QString orderBy;
        if (const auto *order = basic->child(u"orderby"_s); order && !order->children.empty()) {
            if (const auto *prop = order->children.front().child(u"prop"_s); prop && !prop->children.empty())
                orderBy = prop->children.front().name.name;
        }
        int limit = -1;
        if (const auto *limits = basic->child(u"limit"_s)) {
            if (const auto *n = limits->child(u"nresults"_s))
                limit = n->value.toInt();
        }
        QList<QString> found;
        for (auto it = files.cbegin(); it != files.cend(); ++it) {
            const bool inScope = std::any_of(scopes.begin(), scopes.end(),
                                             [&](const QString &scope) { return isBelow(it.key(), scope); });
            if (inScope && (!condition || matches(*condition, it.key(), *it)))
                found.append(it.key());
        }
        if (!orderBy.isEmpty()) {
            std::stable_sort(found.begin(), found.end(), [&](const QString &a, const QString &b) {
                return number(valueOf(a, files[a], orderBy)).value_or(0) >
                       number(valueOf(b, files[b], orderBy)).value_or(0);
            });
        }
        if (limit >= 0 && found.size() > limit)
            found.resize(limit);
        QByteArray xml;
        for (const auto &path : found)
            xml += fileResponse(path, files[path]);
        sendMultistatus(socket, xml);
    }

    // MARK: Requests

    void respond(QTcpSocket *socket, const Seen &seen)
    {
        const QByteArray &method = seen.method;
        if (method == "SEARCH")
            return search(socket, seen);
        if (seen.path.startsWith(u"/index.php/apps/photos/api/v1/config/"_s) && method == "PUT") {
            const QString key = seen.path.section(u'/', -1);
            const auto json = QJsonDocument::fromJson(seen.body).object();
            if (!json.value(u"value").isString())
                return send(socket, 400);
            config.insert(key, json.value(u"value").toString());
            return send(socket, 200, "[]", "application/json");
        }
        if (seen.path.startsWith(u"/ocs/"_s)) {
            const auto data = ocs.constFind(seen.path);
            if (data == ocs.cend() || method != "GET")
                return send(socket, 404);
            const QJsonObject meta{{u"status"_s, u"ok"_s}, {u"statuscode"_s, 200}, {u"message"_s, u"OK"_s}};
            return send(
                socket, 200,
                QJsonDocument(QJsonObject{{u"ocs"_s, QJsonObject{{u"meta"_s, meta}, {u"data"_s, *data}}}}).toJson(),
                "application/json");
        }
        if (m_photosHome && method == "PROPFIND" && seen.path == u"/photos/"_s + user) {
            return sendMultistatus(socket, "<d:response><d:href>/remote.php/dav/photos/" + user.toUtf8() +
                                               "/</d:href><d:propstat><d:prop><d:resourcetype><d:collection/>"
                                               "</d:resourcetype></d:prop><d:status>HTTP/1.1 200 OK</d:status>"
                                               "</d:propstat></d:response>");
        }
        if (seen.path.startsWith(u"/systemtags-assigned"_s) && method == "PROPFIND") {
            QByteArray xml;
            for (const auto &tag : tags) {
                xml += "<d:response><d:href>/remote.php/dav/systemtags-assigned/image/" + QByteArray::number(tag.id) +
                       "</d:href><d:propstat><d:prop><oc:id>" + QByteArray::number(tag.id) +
                       "</oc:id><oc:display-name>" + tag.name.toUtf8() + "</oc:display-name><nc:files-assigned>" +
                       QByteArray::number(tag.members.size()) +
                       "</nc:files-assigned></d:prop><d:status>HTTP/1.1 200 OK</d:status></d:propstat></d:response>";
            }
            return sendMultistatus(socket, xml);
        }
        if (method == "REPORT") {
            const auto root = dav::parseXml(seen.body);
            QSet<qint64> wanted;
            if (const auto *rules = root ? root->child(u"filter-rules"_s) : nullptr) {
                for (const auto &rule : rules->children) {
                    if (rule.name.name == u"systemtag") {
                        for (const auto &tag : tags) {
                            if (tag.id == rule.value.toLongLong())
                                wanted = tag.members;
                        }
                    }
                }
            }
            QByteArray xml;
            for (auto it = files.cbegin(); it != files.cend(); ++it) {
                if (!it->folder && wanted.contains(it->fileId))
                    xml += fileResponse(it.key(), *it);
            }
            return sendMultistatus(socket, xml);
        }
        if (seen.path.startsWith(u"/photos/"_s))
            return respondAlbums(socket, seen);
        const auto path = userPath(seen.path);
        if (!path)
            return send(socket, 404);
        if (method == "GET") {
            const auto it = files.constFind(*path);
            if (it == files.cend() || it->folder)
                return send(socket, 404);
            return send(socket, 200, "original of " + path->toUtf8(), it->mime.toUtf8());
        }
        if (method == "PROPFIND") {
            const auto it = files.constFind(*path);
            if (it == files.cend())
                return send(socket, 404);
            QByteArray xml = fileResponse(*path, *it);
            if (seen.headers.value("depth") == "1" && it->folder) {
                for (auto child = files.cbegin(); child != files.cend(); ++child) {
                    if (child.key() != u"/" && parentOf(child.key()) == *path)
                        xml += fileResponse(child.key(), *child);
                }
            }
            return sendMultistatus(socket, xml);
        }
        if (method == "PROPPATCH") {
            if (!files.contains(*path))
                return send(socket, 404);
            if (seen.body.contains("<oc:favorite>1</oc:favorite>"))
                files[*path].favorite = true;
            else if (seen.body.contains("<oc:favorite>0</oc:favorite>"))
                files[*path].favorite = false;
            return sendMultistatus(socket, {});
        }
        if (method == "COPY") {
            // Into an album: the destination is …/photos/<user>/albums/<name>/<child>.
            if (!files.contains(*path))
                return send(socket, 404);
            const QStringList to = decodedPath(seen.headers.value("destination")).split(u'/', Qt::SkipEmptyParts);
            if (to.value(0) != u"photos" || to.value(2) != u"albums" || !albums.contains(to.value(3)))
                return send(socket, 404);
            if (albums[to.value(3)].contains(to.value(4)))
                return send(socket, 409); // already in the album
            albums[to.value(3)].insert(to.value(4));
            return send(socket, 201);
        }
        if (method == "PUT") {
            // An upload (whole file). No `OC-FileId` header: the uploader asks for the id.
            if (!files.contains(parentOf(*path)))
                return send(socket, 409);
            if (files.contains(*path) && seen.headers.value("if-none-match") == "*")
                return send(socket, 412);
            addFile(*path, nextId++, 0, 1);
            return send(socket, 201);
        }
        if (method == "MKCOL") {
            if (files.contains(*path))
                return send(socket, 405);
            if (!files.contains(parentOf(*path)))
                return send(socket, 409);
            addFolder(*path);
            return send(socket, 201);
        }
        if (method == "DELETE" || method == "MOVE") {
            const auto it = files.constFind(*path);
            if (it == files.cend())
                return send(socket, 404);
            if (const QByteArray ifMatch = seen.headers.value("if-match"); !ifMatch.isEmpty()) {
                const QString current = it->folder ? folderETag(*path) : it->etag;
                if (ifMatch != '"' + current.toUtf8() + '"')
                    return send(socket, 412);
            }
            if (method == "DELETE") {
                for (auto f = files.begin(); f != files.end();)
                    f = (f.key() == *path || isBelow(f.key(), *path)) ? files.erase(f) : std::next(f);
                return send(socket, 204);
            }
            const auto destination = userPathOfUrl(seen.headers.value("destination"));
            if (!destination)
                return send(socket, 502);
            if (*destination == *path)
                return send(socket, 403); // onto itself
            if (files.contains(*destination) && seen.headers.value("overwrite") == "F")
                return send(socket, 412);
            if (!files.contains(parentOf(*destination)))
                return send(socket, 409);
            QMap<QString, Entry> moved;
            for (auto f = files.begin(); f != files.end();) {
                if (f.key() == *path || isBelow(f.key(), *path)) {
                    moved.insert(*destination + f.key().mid(path->size()), *f);
                    f = files.erase(f);
                } else {
                    f = std::next(f);
                }
            }
            files.insert(moved);
            return send(socket, 201);
        }
        send(socket, 405);
    }

    void respondAlbums(QTcpSocket *socket, const Seen &seen)
    {
        // /photos/<user>/albums/<name>[/<child>]
        const QStringList parts = seen.path.split(u'/', Qt::SkipEmptyParts);
        if (parts.size() < 3 || parts[2] != u"albums")
            return send(socket, 404);
        const QString name = parts.value(3);
        const QString child = parts.value(4);
        const QByteArray &method = seen.method;
        if (method == "MKCOL") {
            if (albums.contains(name))
                return send(socket, 405);
            albums.insert(name, {});
            return send(socket, 201);
        }
        if (!albums.contains(name))
            return send(socket, 404);
        if (method == "PROPFIND") {
            return sendMultistatus(socket,
                                   "<d:response><d:href>/remote.php/dav/photos/" + user.toUtf8() + "/albums/" +
                                       QUrl::toPercentEncoding(name) +
                                       "/</d:href><d:propstat><d:prop><d:resourcetype><d:collection/></d:resourcetype>"
                                       "</d:prop><d:status>HTTP/1.1 200 OK</d:status></d:propstat></d:response>");
        }
        if (method == "DELETE") {
            if (child.isEmpty())
                albums.remove(name);
            else if (!albums[name].remove(child))
                return send(socket, 404);
            return send(socket, 204);
        }
        if (method == "MOVE") {
            const QStringList to = decodedPath(seen.headers.value("destination")).split(u'/', Qt::SkipEmptyParts);
            const QString newName = to.value(3);
            if (albums.contains(newName))
                return send(socket, seen.headers.value("overwrite") == "F" ? 412 : 409);
            albums.insert(newName, albums.take(name));
            return send(socket, 201);
        }
        send(socket, 405);
    }

    QTcpServer m_server;
    QHash<QTcpSocket *, QByteArray> m_buffers;
    bool m_photosHome = false;
    int m_etags = 0;
};

} // namespace ncp::test
