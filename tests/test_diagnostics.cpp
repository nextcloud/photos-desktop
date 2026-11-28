// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "core/Diagnostics.h"
#include "core/Policy.h"
#include "domain/Redaction.h"

#include <QFileInfo>
#include <QTemporaryDir>
#include <QTest>

using namespace ncp;
using namespace Qt::StringLiterals;

class TestDiagnostics : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void redactsAddressesAndNames()
    {
        using domain::Redaction::redact;
        QCOMPARE(redact(u"GET https://cloud.example.com/remote.php/dav/files/alice/x.jpg failed"_s),
                 u"GET <url> failed"_s);
        QCOMPARE(redact(u"Authorization: Bearer abc.DEF-123"_s), u"Authorization: Bearer <token>"_s);
        QCOMPARE(redact(u"qrc:/qt/qml/Nextcloud/Photos/Viewer.qml:133: warning"_s), u"<url> warning"_s);
        QCOMPARE(redact(u"opening /Photos/2026/IMG_1234.HEIC"_s), u"opening <path>"_s);
        QCOMPARE(redact(u"decoded IMG_1234.HEIC in 20 ms"_s), u"decoded <file> in 20 ms"_s);
        QCOMPARE(redact(u"mail alice@example.org"_s), u"mail <address>"_s);
        QCOMPARE(redact(u"connected to cloud.example.com"_s), u"connected to <host>"_s);
        QCOMPARE(redact(u"connected to 192.168.1.20:8080"_s), u"connected to <host>"_s);
        QCOMPARE(redact(u"token 0123456789abcdefghijABCDEFGHIJ"_s), u"token <token>"_s);
        QCOMPARE(redact(u"C:\\Users\\alice\\Pictures\\a.jpg"_s), u"<path>"_s);
        // Account strings anywhere; short ones only as whole words.
        QCOMPARE(redact(u"logged in as Alice Smith (alice)"_s, {u"alice"_s, u"Alice Smith"_s}),
                 u"logged in as <account> (<account>)"_s);
        QCOMPARE(redact(u"bob and bobby"_s, {u"bob"_s}), u"<account> and bobby"_s);
        // Nothing to remove: unchanged.
        QCOMPARE(redact(u"sync finished: 458 items in 1.2 s"_s), u"sync finished: 458 items in 1.2 s"_s);
    }

    void formatsLines()
    {
        const QString line = core::Diagnostics::formatLine(u"2026-11-28T10:00:00Z"_s, u"info"_s, u"ncp.sync"_s,
                                                           u"two\nlines for alice"_s, {u"alice"_s});
        QCOMPARE(line, u"2026-11-28T10:00:00Z info [ncp.sync] two lines for <account>"_s);
    }

    void rotatingLog()
    {
        QTemporaryDir dir;
        core::RotatingLog log(dir.path(), 100, 2);
        for (int i = 0; i < 20; ++i)
            log.append(u"line %1 0123456789"_s.arg(i, 2, 10, QLatin1Char('0')));
        const QStringList files = log.files();
        QCOMPARE(files.size(), 3);
        QVERIFY(files.last().endsWith(u"diagnostics.log"_s));
        for (const auto &file : files)
            QVERIFY(QFileInfo(file).size() <= 100);
        const QString text = log.readAll();
        QVERIFY(text.endsWith(u"line 19 0123456789\n"_s));
        QVERIFY(!text.contains(u"line 00"_s)); // the oldest were dropped
        log.removeAll();
        QVERIFY(log.files().isEmpty());
    }

    void policyFromJson()
    {
        qputenv("NCP_POLICY_FILE", QFINDTESTDATA("fixtures/policy.json").toUtf8());
        const auto policy = core::Policy::load();
        qunsetenv("NCP_POLICY_FILE");
        QCOMPARE(policy.serverUrl, u"https://cloud.example.com/nextcloud"_s);
        QCOMPARE(policy.username, u"alice"_s);
        QVERIFY(policy.disableMultiaccount);
        QVERIFY(policy.enforcePasscodeLock);
        QVERIFY(!policy.disableLog);
        QVERIFY(policy.disableBackup);
        QCOMPARE(policy.mapTileUrl, u"https://tiles.example.com/{z}/{x}/{y}.png"_s);
        QVERIFY(!policy.isEmpty());
        QVERIFY(policy.toMap().value(u"managed"_s).toBool());
    }

    void policyServer()
    {
        core::Policy policy;
        QVERIFY(policy.isEmpty());
        QVERIFY(policy.allowsServer(QUrl(u"https://any.example.com"_s)));
        policy.serverUrl = u"cloud.example.com/nextcloud"_s;
        QVERIFY(policy.allowsServer(QUrl(u"https://cloud.example.com/nextcloud/"_s)));
        QVERIFY(policy.allowsServer(QUrl(u"https://CLOUD.example.com/nextcloud/index.php"_s)));
        QVERIFY(!policy.allowsServer(QUrl(u"https://cloud.example.com/"_s)));
        QVERIFY(!policy.allowsServer(QUrl(u"https://evil.example.com/nextcloud"_s)));
        QVERIFY(!policy.allowsServer(QUrl(u"https://cloud.example.com:8443/nextcloud"_s)));
        // Registry values are DWORDs or strings.
        const auto fromRegistry = core::Policy::fromMap({{u"disable_log"_s, 1}, {u"disable_multiaccount"_s, u"0"_s}});
        QVERIFY(fromRegistry.disableLog);
        QVERIFY(!fromRegistry.disableMultiaccount);
    }
};

QTEST_GUILESS_MAIN(TestDiagnostics)
#include "test_diagnostics.moc"
