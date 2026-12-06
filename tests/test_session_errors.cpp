// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The session's actions (the invokables QML calls) when the account database cannot be written or read: none may let
// a `SqlError` out (an exception that leaves an invokable ends the app), each tells the user, and nothing of the
// optimistic change stays.

#include "core/Session.h"
#include "MockNextcloud.h"

#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace ncp;
using namespace Qt::StringLiterals;
using ncp::test::MockNextcloud;

namespace {

struct Fixture
{
    QTemporaryDir dir;
    MockNextcloud server;
    std::unique_ptr<core::Session> session;

    Fixture()
    {
        Account account;
        account.serverUrl = server.url().toString();
        account.userId = u"alice"_s;
        account.loginName = u"alice"_s;
        session =
            std::make_unique<core::Session>(account, u"secret"_s, dir.filePath(u"data"_s), dir.filePath(u"cache"_s));
    }
};

} // namespace

class TestSessionErrors : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void actionsReportDatabaseErrors()
    {
        // SQLITE_BUSY after the busy timeout (as while a long write of another connection runs), for every action
        // that writes: none may throw (an exception that leaves an invokable ends the app), each tells the user, and
        // nothing of the optimistic change stays.
        Fixture f;
        auto &library = f.session->store();
        MediaItem m;
        m.fileId = 7;
        m.path = u"/Photos/a.jpg"_s;
        m.name = u"a.jpg"_s;
        m.mimeType = u"image/jpeg"_s;
        m.kind = MediaKind::Image;
        m.etag = u"e"_s;
        m.capturedAt = 1000;
        library.upsert({m});
        library.db().run(u"INSERT INTO album(id, kind, name, title, location, itemCount, lastModified) "
                         u"VALUES ('own:Trip', 'own', 'Trip', 'Trip', '', 0, 0)"_s);
        library.addAlbumItems(u"own:Trip"_s, {{m, u"7-a.jpg"_s, u"user"_s, m.path}});
        QStringList messages;
        connect(f.session.get(), &core::Session::message, this, [&](const QString &text) { messages.append(text); });

        store::AccountStore blocker(f.session->databasePath());
        library.db().exec(u"PRAGMA busy_timeout = 20"_s);
        blocker.db().exec(u"BEGIN IMMEDIATE"_s);
        int expected = 0;
        const auto told = [&] { return messages.size() == ++expected; };
        f.session->toggleFavorite(7);
        QVERIFY(told());
        f.session->setFavorite({7}, true);
        QVERIFY(told());
        f.session->deleteItems({7});
        QVERIFY(told());
        f.session->archiveItems({7}, true);
        QVERIFY(told());
        QCOMPARE(f.session->createAlbum(u"New"_s), QString()); // no id for an album that was not created
        QVERIFY(told());
        f.session->renameAlbum(u"own:Trip"_s, u"Journey"_s);
        QVERIFY(told());
        f.session->deleteAlbum(u"own:Trip"_s);
        QVERIFY(told());
        f.session->addToAlbum(u"own:Trip"_s, {7});
        QVERIFY(told());
        f.session->removeFromAlbum(u"own:Trip"_s, {7});
        QVERIFY(told());
        f.session->setAlbumCover(u"own:Trip"_s, 7);
        QVERIFY(told());
        f.session->setAlbumCollaborators(u"own:Trip"_s, {});
        QVERIFY(told());
        QVERIFY(f.session->setUploadFolder(u"/Uploads"_s));
        QVERIFY(told());
        blocker.db().exec(u"ROLLBACK"_s);

        // Nothing was queued and nothing changed.
        QCOMPARE(library.db().scalar(u"SELECT count(*) FROM operation"_s).value_or(-1).toInt(), 0);
        QVERIFY(library.item(7));
        QVERIFY(!library.item(7)->isFavorite);
        QCOMPARE(f.session->album(u"own:Trip"_s).value(u"title"_s).toString(), u"Trip"_s);
        QVERIFY(!library.albumChildName(u"own:Trip"_s, 7).isEmpty());
        QVERIFY(f.session->album(u"own:New"_s).isEmpty());

        // Reads that fail (the table is gone): empty answers, no exception.
        blocker.db().exec(u"ALTER TABLE album RENAME TO albumGone"_s);
        QVERIFY(f.session->album(u"own:Trip"_s).isEmpty());
        QVERIFY(f.session->recentAlbums().isEmpty());
        f.session->setAlbumCollaborators(u"own:Trip"_s, {});
        blocker.db().exec(u"ALTER TABLE albumGone RENAME TO album"_s);
        blocker.db().exec(u"ALTER TABLE media RENAME TO mediaGone"_s);
        QSignalSpy exported(f.session.get(), &core::Session::exportFinished);
        QSignalSpy originalFailed(f.session.get(), &core::Session::originalFailed);
        f.session->toggleFavorite(7);
        f.session->exportItems({7}, f.dir.filePath(u"export"_s));
        f.session->requestOriginal(7);
        QVERIFY(f.session->cachedOriginal(7).isEmpty());
        QCOMPARE(exported.count(), 1);
        QCOMPARE(originalFailed.count(), 1);
        blocker.db().exec(u"ALTER TABLE mediaGone RENAME TO media"_s);
    }
};

QTEST_GUILESS_MAIN(TestSessionErrors)
#include "test_session_errors.moc"
