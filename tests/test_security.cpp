// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Login and connection security: unencrypted servers and Login Flow URLs, policies with schemes, redirects that would
// carry the app password to another server, 3xx answers that are not success, no cookies between accounts, file names
// from the server on export, the development secrets file. Network cases run against an in-process HTTP server.

#include "core/Policy.h"
#include "core/Secrets.h"
#include "domain/LocalFileName.h"
#include "net/Client.h"
#include "net/Login.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;
using namespace ncp;

namespace {

/// Answers each request with what `respond` returns for its request line and head; records the heads it got.
class Server : public QObject
{
public:
    std::function<QByteArray(const QByteArray &line, const QByteArray &head)> respond;
    QList<QByteArray> heads;

    Server()
    {
        m_server.listen(QHostAddress::LocalHost);
        connect(&m_server, &QTcpServer::newConnection, this, [this] {
            while (auto *socket = m_server.nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, this, [this, socket] { read(socket); });
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            }
        });
    }
    quint16 port() const { return m_server.serverPort(); }
    QUrl url(const QString &path = u"/"_s, const QString &host = u"127.0.0.1"_s) const
    {
        return QUrl(u"http://%1:%2%3"_s.arg(host).arg(port()).arg(path));
    }

private:
    void read(QTcpSocket *socket)
    {
        QByteArray &buffer = m_buffers[socket];
        buffer += socket->readAll();
        const qsizetype end = buffer.indexOf("\r\n\r\n");
        if (end < 0)
            return;
        const QByteArray head = buffer.left(end);
        qint64 length = 0;
        for (const QByteArray &line : head.split('\n')) {
            if (line.toLower().startsWith("content-length:"))
                length = line.mid(15).trimmed().toLongLong();
        }
        if (buffer.size() < end + 4 + length)
            return;
        buffer.remove(0, end + 4 + length);
        heads.append(head);
        const QByteArray line = head.left(head.indexOf("\r\n"));
        socket->write(respond ? respond(line, head) : QByteArray("HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n"));
        socket->flush();
    }

    QTcpServer m_server;
    QHash<QTcpSocket *, QByteArray> m_buffers;
};

QByteArray answer(const QByteArray &status, const QByteArray &headers = {}, const QByteArray &body = {})
{
    return "HTTP/1.1 " + status + "\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n" + headers + "\r\n" +
           body;
}

} // namespace

class TestSecurity : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void unencryptedServersNeedConsent()
    {
        QVERIFY(net::Login::needsInsecureConsent(QUrl(u"http://cloud.example.com"_s)));
        QVERIFY(!net::Login::needsInsecureConsent(QUrl(u"https://cloud.example.com"_s)));
#ifdef NDEBUG
        QVERIFY(net::Login::needsInsecureConsent(QUrl(u"http://localhost:8080"_s)));
#else
        QVERIFY(!net::Login::needsInsecureConsent(QUrl(u"http://localhost:8080"_s)));
#endif
        // A typed http:// address stays http (the login page asks before it is used).
        QCOMPARE(net::Login::normalizeServerAddress(u"http://cloud.example.com"_s)->scheme(), u"http"_s);
    }

    void loginFlowUrls()
    {
        const QUrl https(u"https://cloud.example.com"_s);
        const QUrl http(u"http://cloud.example.com"_s);
        QVERIFY(net::Login::isAcceptableFlowUrl(QUrl(u"https://cloud.example.com/login/v2/flow/x"_s), https));
        QVERIFY(net::Login::isAcceptableFlowUrl(QUrl(u"https://sso.example.com/login"_s), https));
        QVERIFY(!net::Login::isAcceptableFlowUrl(QUrl(u"http://cloud.example.com/login"_s), https));
        QVERIFY(net::Login::isAcceptableFlowUrl(QUrl(u"http://cloud.example.com/login"_s), http));
        QVERIFY(!net::Login::isAcceptableFlowUrl(QUrl(u"file:///etc/passwd"_s), https));
        QVERIFY(!net::Login::isAcceptableFlowUrl(QUrl(u"javascript:alert(1)"_s), https));
        QVERIFY(!net::Login::isAcceptableFlowUrl(QUrl(u"ms-settings:privacy"_s), http));
        QVERIFY(!net::Login::isAcceptableFlowUrl(QUrl(), https));
    }

    void startFlowRefusesOtherSchemes()
    {
        Server server;
        QByteArray login = "file:///etc/passwd";
        server.respond = [&](const QByteArray &, const QByteArray &) {
            return answer("200 OK", "Content-Type: application/json\r\n",
                          R"({"poll":{"token":"t","endpoint":")" + server.url(u"/poll"_s).toEncoded() +
                              R"("},"login":")" + login + R"("})");
        };
        QVERIFY_THROWS_EXCEPTION(net::NetworkError, net::Login::startFlow(server.url()));
        login = server.url(u"/login"_s).toEncoded();
        const auto flow = net::Login::startFlow(server.url());
        QCOMPARE(flow.loginUrl, server.url(u"/login"_s));
    }

    void loginLinksNeedAWebServer()
    {
        QVERIFY(net::Login::parseLoginUrl(u"nc://login/server:https://c.example&user:a&password:x"_s));
        QVERIFY(net::Login::parseLoginUrl(u"nc://login/server:http://c.example&user:a&password:x"_s));
        QVERIFY(!net::Login::parseLoginUrl(u"nc://login/server:file:///tmp&user:a&password:x"_s));
        QVERIFY(!net::Login::parseLoginUrl(u"nc://login/server:ftp://c.example&user:a&password:x"_s));
    }

    void policyComparesScheme()
    {
        const auto policy = core::Policy::fromMap({{u"serverUrl"_s, u"https://corp.example.com/nextcloud"_s}});
        QVERIFY(policy.allowsServer(QUrl(u"https://corp.example.com/nextcloud"_s)));
        QVERIFY(!policy.allowsServer(QUrl(u"http://corp.example.com/nextcloud"_s)));
        QVERIFY(!policy.allowsServer(QUrl(u"http://corp.example.com:443/nextcloud"_s)));
        // Without a scheme the policy means https.
        const auto bare = core::Policy::fromMap({{u"serverUrl"_s, u"corp.example.com"_s}});
        QVERIFY(bare.allowsServer(QUrl(u"https://corp.example.com"_s)));
        QVERIFY(!bare.allowsServer(QUrl(u"http://corp.example.com"_s)));
        const auto plain = core::Policy::fromMap({{u"serverUrl"_s, u"http://corp.example.com"_s}});
        QVERIFY(plain.allowsServer(QUrl(u"http://corp.example.com"_s)));
        QVERIFY(!plain.allowsServer(QUrl(u"https://corp.example.com"_s)));
    }

    void sameOrigin()
    {
        using net::HttpClient;
        QVERIFY(HttpClient::isSameOrigin(QUrl(u"https://a.example/x"_s), QUrl(u"https://A.example:443/y"_s)));
        QVERIFY(!HttpClient::isSameOrigin(QUrl(u"https://a.example/x"_s), QUrl(u"http://a.example/x"_s)));
        QVERIFY(!HttpClient::isSameOrigin(QUrl(u"https://a.example/x"_s), QUrl(u"https://b.example/x"_s)));
        QVERIFY(!HttpClient::isSameOrigin(QUrl(u"https://a.example/x"_s), QUrl(u"https://a.example:8443/x"_s)));
    }

    void redirectsStayOnTheServer()
    {
        Server server;
        Server other;
        other.respond = [](const QByteArray &, const QByteArray &) { return answer("200 OK", {}, "stolen"); };
        server.respond = [&](const QByteArray &line, const QByteArray &) {
            if (line.contains(" /same "))
                return answer("302 Found", "Location: /target\r\n");
            if (line.contains(" /away "))
                return answer("302 Found", "Location: " + other.url(u"/grab"_s).toEncoded() + "\r\n");
            if (line.contains(" /host "))
                return answer("307 Temporary Redirect",
                              "Location: " + server.url(u"/target"_s, u"localhost"_s).toEncoded() + "\r\n");
            return answer("200 OK", {}, "ok");
        };
        const net::ServerConnection connection(server.url(), u"alice"_s, u"alice"_s, u"secret"_s);
        const net::DavClient dav(connection);

        // The same server: followed.
        QCOMPARE(dav.get(server.url(u"/same"_s)).data, QByteArray("ok"));

        // Another server (port, or host name): refused, and the password never reaches it.
        try {
            dav.get(server.url(u"/away"_s));
            QFAIL("a redirect to another server was followed");
        } catch (const net::NetworkError &error) {
            QCOMPARE(error.kind(), net::NetworkError::Kind::Http);
        }
        QVERIFY(other.heads.isEmpty());
        QVERIFY_THROWS_EXCEPTION(net::NetworkError, dav.get(server.url(u"/host"_s)));
        for (const auto &head : server.heads)
            QVERIFY(!head.contains("Host: localhost"));
    }

    void redirectsAreNotSuccess()
    {
        Server server;
        server.respond = [&](const QByteArray &line, const QByteArray &) {
            if (line.startsWith("DELETE"))
                return answer("302 Found", "Location: http://192.0.2.1/elsewhere\r\n");
            if (line.startsWith("MOVE"))
                return answer("304 Not Modified");
            return answer("301 Moved Permanently");
        };
        const net::ServerConnection connection(server.url(), u"alice"_s, u"alice"_s, u"secret"_s);
        const net::DavClient dav(connection);
        QVERIFY_THROWS_EXCEPTION(net::NetworkError, dav.remove(connection.filesUrl(u"/a.jpg"_s)));
        QVERIFY_THROWS_EXCEPTION(net::NetworkError,
                                 dav.move(connection.filesUrl(u"/a.jpg"_s), connection.filesUrl(u"/b.jpg"_s)));
        QVERIFY_THROWS_EXCEPTION(net::NetworkError, dav.mkcol(connection.filesUrl(u"/Folder"_s)));
        QTemporaryDir dir;
        const QString file = dir.filePath(u"x.jpg"_s);
        QVERIFY_THROWS_EXCEPTION(net::NetworkError, dav.download(connection.filesUrl(u"/x.jpg"_s), file));
        QVERIFY(!QFileInfo::exists(file));

        QVERIFY(!net::NetworkError::fromStatus(204, {}));
        QVERIFY(net::NetworkError::fromStatus(302, {}));
        QVERIFY(net::NetworkError::fromStatus(304, {}));
        QVERIFY(!net::NetworkError::fromStatus(302, {})->isTransient());
    }

    void noCookies()
    {
        Server server;
        server.respond = [](const QByteArray &, const QByteArray &) {
            return answer("200 OK",
                          "Set-Cookie: oc_session=abc; Path=/\r\nSet-Cookie: nc_sameSiteCookielax=true; Path=/\r\n");
        };
        net::Request request;
        request.url = server.url(u"/one"_s);
        net::HttpClient::forCurrentThread().send(request);
        request.url = server.url(u"/two"_s);
        net::HttpClient::forCurrentThread().send(request);
        QCOMPARE(server.heads.size(), 2);
        QVERIFY(!server.heads.last().toLower().contains("cookie:"));
    }

    void exportFileNames()
    {
        using domain::LocalFileName::sanitized;
        QCOMPARE(sanitized(u"IMG_0001.JPG"_s, 7), u"IMG_0001.JPG"_s);
        QCOMPARE(sanitized(u"../../.bashrc"_s, 7), u".bashrc"_s);
        QCOMPARE(sanitized(u"..\\..\\Startup\\evil.exe"_s, 7), u"evil.exe"_s);
        QCOMPARE(sanitized(u"/etc/passwd"_s, 7), u"passwd"_s);
        QCOMPARE(sanitized(u"C:evil.jpg"_s, 7), u"evil.jpg"_s);
        QCOMPARE(sanitized(u".."_s, 7), u"photo-7"_s);
        QCOMPARE(sanitized(u"."_s, 7), u"photo-7"_s);
        QCOMPARE(sanitized(u""_s, 7), u"photo-7"_s);
        QCOMPARE(sanitized(u"photos/"_s, 7), u"photo-7"_s);
        QCOMPARE(sanitized(u"a\nb\u0001c.jpg"_s, 7), u"a_b_c.jpg"_s);
        QCOMPARE(sanitized(u"what?<>|*\".jpg"_s, 7), u"what______.jpg"_s);
        QCOMPARE(sanitized(u"trailing. . "_s, 7), u"trailing"_s);
        QCOMPARE(sanitized(u"CON"_s, 7), u"_CON"_s);
        QCOMPARE(sanitized(u"nul.jpg"_s, 7), u"_nul.jpg"_s);
        QCOMPARE(sanitized(u"com1.tar.gz"_s, 7), u"_com1.tar.gz"_s);
        QCOMPARE(sanitized(u"Console.jpg"_s, 7), u"Console.jpg"_s);
        const QString longName = QString(300, u'x') + u".jpeg"_s;
        QCOMPARE(sanitized(longName, 7).size(), 200);
        QVERIFY(sanitized(longName, 7).endsWith(u".jpeg"_s));

        QTemporaryDir dir;
        using domain::LocalFileName::isInside;
        QVERIFY(isInside(dir.path(), dir.filePath(u"a.jpg"_s)));
        QVERIFY(!isInside(dir.path(), dir.filePath(u"../a.jpg"_s)));
        QVERIFY(!isInside(dir.path(), dir.path() + u"-other/a.jpg"_s));

        using domain::LocalFileName::uniquePath;
        QFile first(dir.filePath(u"a.jpg"_s));
        QVERIFY(first.open(QIODevice::WriteOnly));
        first.close();
        QFile second(dir.filePath(u"README"_s));
        QVERIFY(second.open(QIODevice::WriteOnly));
        second.close();
        QCOMPARE(uniquePath(dir.path(), u"a.jpg"_s), dir.filePath(u"a (2).jpg"_s));
        QCOMPARE(uniquePath(dir.path(), u"README"_s), dir.filePath(u"README (2)"_s));
        QCOMPARE(uniquePath(dir.path(), u"b.jpg"_s), dir.filePath(u"b.jpg"_s));
    }

    void developmentSecretsAreUserOnly()
    {
        if (!core::Secrets::usesDevelopmentStore())
            QSKIP("secrets go to the system keychain in this build");
        QStandardPaths::setTestModeEnabled(true);
        const QString path = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + u"/dev-secrets.json"_s;
        QFile::remove(path);
        QVERIFY(core::Secrets::write(u"test-key"_s, u"s3cret"_s));
        QCOMPARE(core::Secrets::read(u"test-key"_s).value_or(QString()), u"s3cret"_s);
#ifndef Q_OS_WIN
        QCOMPARE(QFile::permissions(path) & (QFileDevice::ReadGroup | QFileDevice::WriteGroup | QFileDevice::ReadOther |
                                             QFileDevice::WriteOther),
                 QFileDevice::Permissions());
#endif
        core::Secrets::remove(u"test-key"_s);
        QFile::remove(path);
    }
};

QTEST_GUILESS_MAIN(TestSecurity)
#include "test_security.moc"
