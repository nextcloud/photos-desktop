// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "net/Trashbin.h"

#include <QFile>
#include <QTest>

using namespace ncp;
using namespace Qt::StringLiterals;

class TestTrashbin : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void parsesMediaNewestFirst()
    {
        QFile file(QFINDTESTDATA("fixtures/multistatus-trash.xml"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto resources = dav::parseMultiStatus(file.readAll());
        QVERIFY(resources);
        const auto items = net::Trashbin::parse(*resources);
        // The folder and the JSON file are left out; the video was deleted last.
        QCOMPARE(items.size(), size_t(2));
        QCOMPARE(items[0].name, u"Clip one.mov"_s);
        QCOMPARE(items[0].trashName, u"Clip one.mov.d1795900000"_s);
        QVERIFY(items[0].isVideo());
        QVERIFY(!items[0].hasPreview);
        QCOMPARE(items[1].fileId, FileId(6775));
        QCOMPARE(items[1].originalLocation, u"Photos/2026/IMG_1.jpg"_s);
        QCOMPARE(items[1].deletedAt, 1795821385.0);
        QCOMPARE(items[1].size, qint64(2048));
    }

    void urls()
    {
        const net::ServerConnection connection(QUrl(u"https://cloud.example.com"_s), u"alice"_s, u"alice"_s, u"secret"_s);
        const net::Trashbin trash(connection);
        QCOMPARE(trash.previewUrl(6775, 256).toString(),
                 u"https://cloud.example.com/index.php/apps/files_trashbin/preview?fileId=6775&x=256&y=256"_s);
    }
};

QTEST_GUILESS_MAIN(TestTrashbin)
#include "test_trashbin.moc"
