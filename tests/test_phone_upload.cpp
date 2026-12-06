// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// "Add from Phone…" (SPEC-2026-11-27 §8.9): the service's look for arrivals against the in-process server. What
// arrives goes into the index through the session's store and into the album through the outbox; files that were
// there before do not count. (The link itself needs the sharing API, which the mock server does not have.)

#include "core/PhoneUploadService.h"
#include "core/Session.h"
#include "MockNextcloud.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

using namespace ncp;
using namespace Qt::StringLiterals;
using ncp::test::MockNextcloud;

class TestPhoneUpload : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(u"ncp-test"_s);
        QCoreApplication::setApplicationName(u"test_phone_upload"_s);
    }

    void arrivalsGoIntoTheIndexAndTheAlbum()
    {
        QTemporaryDir dir;
        MockNextcloud server;
        const QString folder = u"/Photos/From phone/2026-12-06"_s;
        server.addFolder(u"/Photos"_s);
        server.addFolder(u"/Photos/From phone"_s);
        server.addFolder(folder);
        server.addFile(folder + u"/before.jpg"_s, 5, 1000);
        Account account;
        account.serverUrl = server.url().toString();
        account.userId = account.loginName = u"alice"_s;
        core::Session session(account, u"x"_s, dir.filePath(u"data"_s), dir.filePath(u"cache"_s));
        QSignalSpy outbox(&session, &core::Session::outboxRunRequested);
        QSignalSpy sync(&session, &core::Session::syncRequested);

        core::PhoneUploadService service(&session);
        QSignalSpy arrived(&service, &core::PhoneUploadService::arrived);
        service.poll(); // no link: nothing is asked
        QTest::qWait(50);
        QCOMPARE(server.requests.size(), 0);

        service.watch(folder, {5});
        service.poll();
        QTRY_VERIFY(server.count("PROPFIND") >= 1);
        QTest::qWait(100);
        QCOMPARE(arrived.count(), 0); // what was there before the link is not an arrival
        QCOMPARE(service.arrivals(), 0);

        server.addFile(folder + u"/one.jpg"_s, 7, 2000);
        server.addFile(folder + u"/two.jpg"_s, 8, 3000);
        service.poll();
        QTRY_COMPARE(arrived.count(), 1);
        QCOMPARE(arrived.first().at(0).toInt(), 2);
        QCOMPARE(service.arrivals(), 2);
        // In the index at once (through the session's connection), before the sync that is asked for.
        QVERIFY(session.store().item(7).has_value());
        QCOMPARE(session.store().item(8)->path, folder + u"/two.jpg"_s);
        QVERIFY(!session.store().item(5).has_value());
        QCOMPARE(sync.count(), 1);
        QCOMPARE(outbox.count(), 0); // no album chosen

        // Looked at again: nothing new.
        service.poll();
        QTRY_VERIFY(server.count("PROPFIND") >= 3);
        QTest::qWait(100);
        QCOMPARE(arrived.count(), 1);

        // With an album: the arrival is added through the outbox.
        const QString albumId = session.createAlbum(u"Party"_s);
        QVERIFY(!albumId.isEmpty());
        const int before =
            session.store().db().scalar(u"SELECT count(*) FROM operation WHERE kind = 'albumAdd'"_s)->toInt();
        service.setAlbumId(albumId);
        server.addFile(folder + u"/three.jpg"_s, 9, 4000);
        service.poll();
        QTRY_COMPARE(arrived.count(), 2);
        QCOMPARE(arrived.last().at(0).toInt(), 3);
        QCOMPARE(arrived.last().at(1).toString(), u"three.jpg"_s);
        QCOMPARE(session.store().db().scalar(u"SELECT count(*) FROM operation WHERE kind = 'albumAdd'"_s)->toInt(),
                 before + 1);
        const auto payload =
            QJsonDocument::fromJson(session.store()
                                        .db()
                                        .scalar(u"SELECT payload FROM operation WHERE kind = 'albumAdd'"_s)
                                        ->toString()
                                        .toUtf8())
                .object();
        QCOMPARE(payload.value(u"albumId").toString(), albumId);
        QVERIFY(outbox.count() >= 1);

        // Stopped: the timer's and later looks do nothing.
        service.stop();
        const auto requests = server.requests.size();
        service.poll();
        QTest::qWait(50);
        QCOMPARE(server.requests.size(), requests);
        session.shutdown();
    }
};

QTEST_GUILESS_MAIN(TestPhoneUpload)
#include "test_phone_upload.moc"
