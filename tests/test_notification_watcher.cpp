// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// core::NotificationWatcher against a scripted local server (TinyHttpServer.h) and, when Qt WebSockets is there, a
// local notify_push socket: the notifications list with its ETag, what counts as new, a request the server never
// answers ended by stop(), the socket's login and its messages.

#include "core/NotificationWatcher.h"
#include "TinyHttpServer.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTest>
#include <QThreadPool>

#ifdef NCP_TEST_WEBSOCKETS
#include <QWebSocket>
#include <QWebSocketServer>
#endif

using namespace ncp;
using namespace Qt::StringLiterals;
using core::NotificationWatcher;
using test::TinyHttpServer;

namespace {

/// The notifications app's list as the server sends it.
QByteArray listOf(const QList<std::pair<int, QString>> &notifications)
{
    QJsonArray data;
    for (const auto &[id, app] : notifications) {
        data.append(QJsonObject{{u"notification_id"_s, id},
                                {u"app"_s, app},
                                {u"object_type"_s, u"album"_s},
                                {u"object_id"_s, u"42"_s},
                                {u"subject"_s, u"Subject %1"_s.arg(id)},
                                {u"message"_s, u"Message %1"_s.arg(id)}});
    }
    const QJsonObject meta{{u"status"_s, u"ok"_s}, {u"statuscode"_s, 200}};
    return QJsonDocument(QJsonObject{{u"ocs"_s, QJsonObject{{u"meta"_s, meta}, {u"data"_s, data}}}}).toJson();
}

NotificationWatcher::Timing quiet()
{
    // Nothing on its own: the tests ask for each fetch.
    NotificationWatcher::Timing timing;
    timing.firstFetchMs = 3'600'000;
    timing.pollMs = 3'600'000;
    timing.pushPollMs = 3'600'000;
    return timing;
}

net::ServerConnection connectionTo(const TinyHttpServer &server)
{
    return net::ServerConnection(server.url(), u"alice"_s, u"alice"_s, u"secret"_s);
}

} // namespace

class TestNotificationWatcher : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase() { qRegisterMetaType<std::vector<net::Notifications::ServerNotification>>(); }

    void theListIsPolledWithItsETagAndOnlyNewsIsReported()
    {
        TinyHttpServer server;
        QList<std::pair<int, QString>> listed{{12, u"photos"_s}, {15, u"files_sharing"_s}};
        QByteArray etag = "\"v1\"";
        server.handler = [&](const TinyHttpServer::Seen &seen) -> std::optional<TinyHttpServer::Answer> {
            if (seen.headers.value("if-none-match") == etag)
                return TinyHttpServer::Answer{304, {}, {}};
            return TinyHttpServer::Answer{200, listOf(listed), {{"ETag", etag}, {"Content-Type", "application/json"}}};
        };
        NotificationWatcher watcher;
        watcher.setTiming(quiet());
        QSignalSpy arrived(&watcher, &NotificationWatcher::arrived);
        QSignalSpy seen(&watcher, &NotificationWatcher::lastSeenChanged);
        QSignalSpy modes(&watcher, &NotificationWatcher::modeChanged);
        QCOMPARE(watcher.mode(), u"off"_s);
        watcher.start(connectionTo(server), true, false, -1);
        QCOMPARE(watcher.mode(), u"polling"_s);
        QCOMPARE(modes.count(), 1);
        // Never looked at before: what is listed is old news, the newest id is kept.
        watcher.fetchNow();
        QVERIFY(watcher.fetching());
        watcher.fetchNow(); // one at a time
        QTRY_COMPARE(seen.count(), 1);
        QCOMPARE(seen.first().first().toLongLong(), 15);
        QCOMPARE(arrived.count(), 0);
        QCOMPARE(server.count(), 1);
        const auto &first = server.requests.first();
        QCOMPARE(first.method, QByteArray("GET"));
        QVERIFY(first.target.startsWith("/ocs/v2.php/apps/notifications/api/v2/notifications"));
        QVERIFY(first.headers.value("authorization").startsWith("Basic "));
        QCOMPARE(first.headers.value("ocs-apirequest"), QByteArray("true"));
        QVERIFY(!first.headers.contains("if-none-match"));
        // Nothing new: the ETag is sent, 304 changes nothing.
        watcher.fetchNow();
        QTRY_COMPARE(server.count(), 2);
        QTRY_VERIFY(!watcher.fetching());
        QCOMPARE(server.requests.last().headers.value("if-none-match"), etag);
        QCOMPARE(seen.count(), 1);
        // Two more, one of them Photos': that one is reported.
        listed.append({16, u"photos"_s});
        listed.append({17, u"spreed"_s});
        etag = "\"v2\"";
        watcher.fetchNow();
        QTRY_COMPARE(arrived.count(), 1);
        const auto fresh = arrived.first().first().value<std::vector<net::Notifications::ServerNotification>>();
        QCOMPARE(fresh.size(), size_t(1));
        QCOMPARE(fresh.front().id, 16);
        QCOMPARE(fresh.front().subject, u"Subject 16"_s);
        QCOMPARE(watcher.lastSeenId(), 17);
        // A server without the notifications app is not asked.
        watcher.start(connectionTo(server), false, false, 17);
        QCOMPARE(watcher.mode(), u"off"_s);
        const int before = server.count();
        watcher.fetchNow();
        QTest::qWait(200);
        QCOMPARE(server.count(), before);
    }

    void theFirstLookComesOnItsOwn()
    {
        TinyHttpServer server;
        server.handler = [](const TinyHttpServer::Seen &) {
            return TinyHttpServer::Answer{200, listOf({{3, u"photos"_s}}), {}};
        };
        NotificationWatcher watcher;
        auto timing = quiet();
        timing.firstFetchMs = 50;
        watcher.setTiming(timing);
        QSignalSpy arrived(&watcher, &NotificationWatcher::arrived);
        // Seen up to 2 the last time the app ran: 3 is news.
        watcher.start(connectionTo(server), true, false, 2);
        QTRY_COMPARE(arrived.count(), 1);
        QCOMPARE(watcher.lastSeenId(), 3);
    }

    void stopEndsARequestTheServerNeverAnswers()
    {
        // The account is switched, signed out, or the app quits while the list is asked for and the server hangs: the
        // worker thread must not wait for the request's time limit.
        TinyHttpServer server;
        server.handler = [](const TinyHttpServer::Seen &) { return std::nullopt; };
        NotificationWatcher watcher;
        auto timing = quiet();
        timing.requestTimeoutMs = 600'000;
        watcher.setTiming(timing);
        QSignalSpy seen(&watcher, &NotificationWatcher::lastSeenChanged);
        watcher.start(connectionTo(server), true, false, -1);
        watcher.fetchNow();
        QTRY_COMPARE(server.count(), 1);
        watcher.stop();
        QVERIFY(!watcher.fetching());
        QVERIFY(QThreadPool::globalInstance()->waitForDone(30'000));
        // Another account right away: its fetch runs, the old answer (none) is not waited for.
        TinyHttpServer other;
        other.handler = [](const TinyHttpServer::Seen &) {
            return TinyHttpServer::Answer{200, listOf({{5, u"photos"_s}}), {}};
        };
        watcher.start(connectionTo(other), true, false, -1);
        watcher.fetchNow();
        QTRY_COMPARE(seen.count(), 1);
        QCOMPARE(watcher.lastSeenId(), 5);
    }

    void notifyPush()
    {
#ifndef NCP_TEST_WEBSOCKETS
        QSKIP("built without Qt WebSockets");
#else
        if (!NotificationWatcher::pushSupported())
            QSKIP("the app was built without Qt WebSockets");
        // The socket the capabilities name: the login is the user name and the app password, then "authenticated".
        QWebSocketServer push(u"notify_push"_s, QWebSocketServer::NonSecureMode);
        QVERIFY(push.listen(QHostAddress::LocalHost));
        QStringList received;
        QPointer<QWebSocket> client;
        bool accept = true;
        connect(&push, &QWebSocketServer::newConnection, this, [&] {
            client = push.nextPendingConnection();
            connect(client, &QWebSocket::textMessageReceived, this, [&](const QString &text) {
                received.append(text);
                if (received.size() == 2)
                    client->sendTextMessage(accept ? u"authenticated"_s : u"err: Invalid credentials"_s);
            });
        });
        TinyHttpServer server;
        server.handler = [&](const TinyHttpServer::Seen &seen) -> std::optional<TinyHttpServer::Answer> {
            if (seen.target.startsWith("/ocs/v2.php/cloud/capabilities")) {
                const QJsonObject endpoints{{u"websocket"_s, u"ws://127.0.0.1:%1/push/ws"_s.arg(push.serverPort())}};
                const QJsonObject capabilities{{u"notify_push"_s, QJsonObject{{u"endpoints"_s, endpoints}}}};
                const QJsonObject meta{{u"status"_s, u"ok"_s}, {u"statuscode"_s, 200}};
                const QJsonObject data{{u"capabilities"_s, capabilities}};
                return TinyHttpServer::Answer{
                    200,
                    QJsonDocument(QJsonObject{{u"ocs"_s, QJsonObject{{u"meta"_s, meta}, {u"data"_s, data}}}}).toJson(),
                    {}};
            }
            return TinyHttpServer::Answer{200, listOf({{9, u"photos"_s}}), {}};
        };
        NotificationWatcher watcher;
        auto timing = quiet();
        timing.reconnectSeconds = {}; // a closed socket is not opened again in this test
        watcher.setTiming(timing);
        QSignalSpy files(&watcher, &NotificationWatcher::filesChanged);
        QSignalSpy arrived(&watcher, &NotificationWatcher::arrived);
        watcher.start(connectionTo(server), true, true, 0);
        QCOMPARE(watcher.mode(), u"polling"_s);
        QTRY_COMPARE(watcher.mode(), u"push"_s);
        QTRY_COMPARE(received.size(), 3);
        QCOMPARE(received, (QStringList{u"alice"_s, u"secret"_s, u"listen notify_file_id"_s}));
        // Files changed: a sync is asked for; a notification: the list is read.
        client->sendTextMessage(u"notify_file"_s);
        client->sendTextMessage(u"notify_file_id [4,5]"_s);
        QTRY_COMPARE(files.count(), 2);
        QCOMPARE(server.count("/notifications"), 0);
        client->sendTextMessage(u"notify_notification"_s);
        QTRY_COMPARE(arrived.count(), 1);
        QCOMPARE(server.count("/notifications"), 1);
        // The socket goes away: back to polling.
        client->close();
        QTRY_COMPARE(watcher.mode(), u"polling"_s);
        // A login the server refuses is not tried again; polling goes on.
        watcher.stop();
        received.clear();
        accept = false;
        timing.reconnectSeconds = {0};
        watcher.setTiming(timing);
        watcher.start(connectionTo(server), true, true, 0);
        QTRY_COMPARE(received.size(), 2);
        QTest::qWait(500);
        QCOMPARE(watcher.mode(), u"polling"_s);
        QCOMPARE(received.size(), 2);
#endif
    }
};

QTEST_GUILESS_MAIN(TestNotificationWatcher)
#include "test_notification_watcher.moc"
