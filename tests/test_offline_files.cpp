// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Offline files (SPEC §7.19) against the in-process server: a pass downloads what the pins want; "Remove all" while
// a pass runs leaves nothing behind.

#include "core/OfflineFiles.h"
#include "MockNextcloud.h"
#include "store/AccountStore.h"
#include "store/OfflineStore.h"

#include <QDir>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

using namespace ncp;
using namespace Qt::StringLiterals;
using ncp::test::MockNextcloud;

class TestOfflineFiles : public QObject
{
    Q_OBJECT

    static MediaItem item(FileId id, const QString &path)
    {
        MediaItem m;
        m.fileId = id;
        m.path = path;
        m.name = path.section(u'/', -1);
        m.mimeType = u"image/jpeg"_s;
        m.kind = MediaKind::Image;
        m.etag = u"e"_s + QString::number(id);
        m.capturedAt = 1000;
        return m;
    }

private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(u"ncp-test"_s);
        QCoreApplication::setApplicationName(u"test_offline_files"_s);
    }

    void removeAllWhileAPassDownloads()
    {
        QTemporaryDir dir;
        MockNextcloud server;
        server.addFile(u"/Photos/a.jpg"_s, 7, 1000);
        server.addFile(u"/Photos/b.jpg"_s, 8, 1000);
        const QString database = dir.filePath(u"library.sqlite"_s);
        store::AccountStore store(database);
        store.migrate();
        store.upsert({item(7, u"/Photos/a.jpg"_s), item(8, u"/Photos/b.jpg"_s)});
        store::Offline::pin(store, u"selection:x"_s, u"Two"_s, {7, 8});

        const QString offline = dir.filePath(u"Offline"_s);
        core::OfflineFiles files(store, database, offline,
                                 net::ServerConnection(server.url(), u"alice"_s, u"alice"_s, u"x"_s));
        files.setKeepOriginals(true);
        QSignalSpy messages(&files, &core::OfflineFiles::message);
        // "Remove all" while the pass waits for the first download.
        bool removed = false;
        server.before = [&](const MockNextcloud::Seen &seen) {
            if (seen.method == "GET" && !removed) {
                removed = true;
                files.removeAll();
            }
        };
        files.start();
        QTRY_VERIFY(!files.pinned().isEmpty());
        files.refresh();
        QTRY_VERIFY(removed);
        QTRY_COMPARE(messages.count(), 1);
        QCOMPARE(messages.first().first().toString(), u"Offline files were removed."_s);
        QTRY_VERIFY(!files.busy());
        // Neither a file nor a row of the pass that ran came back.
        QVERIFY(store::Offline::files(store).empty());
        QVERIFY(store::Offline::pinIds(store).isEmpty());
        QVERIFY(QDir(offline).entryList(QDir::Files).isEmpty());
        files.shutdown();
    }
};

QTEST_GUILESS_MAIN(TestOfflineFiles)
#include "test_offline_files.moc"
