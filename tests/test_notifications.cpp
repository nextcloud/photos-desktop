// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Notifications without a push proxy (SPEC-2026-11-27 §5.5): the OCS list, the Photos filter and the notify_push
// messages.

#include "net/Notifications.h"

#include <QFile>
#include <QJsonDocument>
#include <QTest>

using namespace ncp::net::Notifications;
using namespace Qt::StringLiterals;

class TestNotifications : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void onlyNewPhotosNotifications()
    {
        QFile file(QFINDTESTDATA(u"fixtures/notifications.json"_s));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto all = parse(file.readAll());
        QCOMPARE(all.size(), size_t(4));
        QCOMPARE(all[2].objectId, u"42"_s); // a number in JSON
        const auto fresh = newForPhotos(all, 10);
        QCOMPARE(fresh.size(), size_t(2));
        QCOMPARE(fresh[0].id, 12);
        QCOMPARE(fresh[0].objectType, u"onthisday"_s);
        QCOMPARE(fresh[1].id, 14);
        QCOMPARE(newestId(all, 0), 15);
        QVERIFY(newForPhotos(all, 15).empty());
        QVERIFY(parse("not json").empty());
    }

    void pushEndpointFromCapabilities()
    {
        QFile file(QFINDTESTDATA(u"fixtures/capabilities-notify-push.json"_s));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto caps = QJsonDocument::fromJson(file.readAll()).object();
        QCOMPARE(pushEndpoint(caps), std::optional(QUrl(u"wss://cloud.example.com/push/ws"_s)));
        QCOMPARE(pushEndpoint(QJsonObject{}), std::nullopt);
        const QJsonObject https{
            {u"capabilities"_s,
             QJsonObject{{u"notify_push"_s, QJsonObject{{u"endpoints"_s, QJsonObject{{u"websocket"_s, u"https://x/push"_s}}}}}}}};
        QCOMPARE(pushEndpoint(https), std::nullopt);
    }

    void pushMessages()
    {
        QCOMPARE(parsePushMessage(u"notify_file"_s)->kind, PushEvent::Kind::FilesChanged);
        const auto ids = parsePushMessage(u"notify_file_id [1,2,30]"_s);
        QVERIFY(ids);
        QCOMPARE(ids->fileIds, (QList<qint64>{1, 2, 30}));
        QCOMPARE(parsePushMessage(u"notify_notification\n"_s)->kind, PushEvent::Kind::Notification);
        QCOMPARE(parsePushMessage(u"notify_activity"_s)->kind, PushEvent::Kind::Activity);
        QVERIFY(!parsePushMessage(u"authenticated"_s));
        QVERIFY(!parsePushMessage(u"err: Invalid credentials"_s));
    }
};

QTEST_GUILESS_MAIN(TestNotifications)
#include "test_notifications.moc"
