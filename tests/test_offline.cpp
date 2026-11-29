// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Offline pins and files in the account database (SPEC §7.19), the desktop client's configuration and journal
// (SPEC §5.6), and the sharee search's answer (SPEC §7.6).

#include "net/Sharing.h"
#include "store/AccountStore.h"
#include "store/DesktopClient.h"
#include "store/OfflineStore.h"
#include "store/Sqlite.h"

#include <QDir>
#include <QFileInfo>
#include <QTimeZone>
#include <QDateTime>
#include <QFile>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QTest>

using namespace ncp;
using namespace ncp::store;
using namespace Qt::StringLiterals;

static QByteArray fixture(const char *name)
{
    QFile file(QFINDTESTDATA(QString::fromLatin1("fixtures/") + QString::fromLatin1(name)));
    if (!file.open(QIODevice::ReadOnly))
        qFatal("missing fixture %s", name);
    return file.readAll();
}

static MediaItem media(FileId id, const QString &path, const QString &etag)
{
    MediaItem item;
    item.fileId = id;
    item.path = path;
    item.name = path.section(u'/', -1);
    item.mimeType = u"image/jpeg"_s;
    item.etag = etag;
    item.modifiedAt = 1'700'000'000 + double(id);
    return item;
}

static void touch(const QString &path, const QByteArray &data = "12345")
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(data);
}

class TestOffline : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void pinsWantTheFilesOfTheirCollections()
    {
        QTemporaryDir dir;
        AccountStore store(dir.filePath(u"library.sqlite"_s));
        store.migrate();
        QCOMPARE(store.db().userVersion(), AccountStore::schemaVersion);
        store.upsert({media(1, u"/Photos/a.jpg"_s, u"e1"_s), media(2, u"/Photos/b.jpg"_s, u"e2"_s),
                      media(3, u"/Photos/c.jpg"_s, u"e3"_s), media(4, u"/Photos/d.jpg"_s, u"e4"_s)});
        Album trip;
        trip.name = u"Trip"_s;
        trip.title = u"Trip"_s;
        store.replaceAlbums(AlbumKind::Own, {trip});
        QVERIFY(Offline::allPinnedContentKnown(store)); // nothing pinned

        Offline::pin(store, Offline::albumPinId(trip.id()), u"Trip"_s);
        // The album's content was never read: nothing may be removed yet.
        QVERIFY(!Offline::allPinnedContentKnown(store));
        store.replaceAlbumContent(trip.id(), {{*store.item(1), u"1-a.jpg"_s, u"user"_s, u"/Photos/a.jpg"_s},
                                              {*store.item(2), u"2-b.jpg"_s, u"user"_s, u"/Photos/b.jpg"_s}});
        QVERIFY(Offline::allPinnedContentKnown(store));

        Offline::pin(store, u"selection:x"_s, u"2 items"_s, {2, 3});
        QCOMPARE(Offline::wantedFiles(store), (QSet<FileId>{1, 2, 3}));

        Offline::pin(store, Offline::placePinId(u"Lisboa"_s), u"Lisboa"_s);
        QVERIFY(!Offline::allPinnedContentKnown(store)); // the place's photos are not known
        store.replacePlaces({{u"Lisboa"_s, u"pt"_s, 1, 4}});
        store.replacePlaceContent(u"Lisboa"_s, {*store.item(4)});
        QVERIFY(Offline::allPinnedContentKnown(store));
        QCOMPARE(Offline::wantedFiles(store), (QSet<FileId>{1, 2, 3, 4}));
        QCOMPARE(Offline::pinIds(store).size(), 3);
        QVERIFY(Offline::isPinned(store, u"place:Lisboa"_s));

        Offline::putFile(store, {1, u"e1"_s, u"1-x.jpg"_s, 1000, 1});
        Offline::putFile(store, {2, u"e2"_s, u"2-x.jpg"_s, 500, 1});
        const auto totals = Offline::totals(store);
        QCOMPARE(totals.files, 2);
        QCOMPARE(totals.bytes, qint64(1500));
        QCOMPARE(Offline::fileIds(store), (QSet<FileId>{1, 2}));
        QCOMPARE(Offline::file(store, 2)->localPath, u"2-x.jpg"_s);
        QVERIFY(!Offline::file(store, 3));

        const auto pins = Offline::pins(store);
        QCOMPARE(pins.size(), size_t(3));
        QCOMPARE(pins[0].kind(), u"album"_s);
        QCOMPARE(pins[0].key(), trip.id());
        QCOMPARE(pins[0].wanted, 2);
        QCOMPARE(pins[0].kept, 2);
        QCOMPARE(pins[0].bytes, qint64(1500));
        QCOMPARE(pins[1].wanted, 2);
        QCOMPARE(pins[1].kept, 1);

        Offline::unpin(store, u"selection:x"_s);
        QCOMPARE(Offline::wantedFiles(store), (QSet<FileId>{1, 2, 4}));
        QVERIFY(!store.db().scalar(u"SELECT 1 FROM offlinePinItem"_s));

        Offline::removeFiles(store, {1});
        QCOMPARE(Offline::fileIds(store), QSet<FileId>{2});
        Offline::removeAll(store);
        QVERIFY(Offline::pinIds(store).isEmpty());
        QCOMPARE(Offline::totals(store).files, 0);
    }

    void desktopClientConfigurationPath()
    {
        // server-verify: one path for every reader; the test override; XDG_CONFIG_HOME, except inside Flatpak where
        // it is the sandbox's own folder and the client's is shared at ~/.config/Nextcloud.
        const QByteArray savedCfg = qgetenv("NCP_DESKTOP_CLIENT_CFG");
        const QByteArray savedXdg = qgetenv("XDG_CONFIG_HOME");
        const QByteArray savedFlatpak = qgetenv("FLATPAK_ID");
        qputenv("NCP_DESKTOP_CLIENT_CFG", "/tmp/test-client.cfg");
        QCOMPARE(DesktopClient::defaultConfigPath(), u"/tmp/test-client.cfg"_s);
        qunsetenv("NCP_DESKTOP_CLIENT_CFG");
#if defined(Q_OS_LINUX)
        qunsetenv("FLATPAK_ID");
        qputenv("XDG_CONFIG_HOME", "/home/alice/.myconfig");
        if (!QFileInfo::exists(u"/.flatpak-info"_s))
            QCOMPARE(DesktopClient::defaultConfigPath(), u"/home/alice/.myconfig/Nextcloud/nextcloud.cfg"_s);
        qputenv("FLATPAK_ID", "com.nextcloud.photos");
        QCOMPARE(DesktopClient::defaultConfigPath(), QDir::homePath() + u"/.config/Nextcloud/nextcloud.cfg"_s);
#endif
        auto restore = [](const char *name, const QByteArray &value) {
            if (value.isNull())
                qunsetenv(name);
            else
                qputenv(name, value);
        };
        restore("NCP_DESKTOP_CLIENT_CFG", savedCfg);
        restore("XDG_CONFIG_HOME", savedXdg);
        restore("FLATPAK_ID", savedFlatpak);
    }

    void readsTheDesktopClientConfiguration()
    {
        QTemporaryDir dir;
        const QString sync = dir.filePath(u"Nextcloud"_s);
        const QString other = dir.filePath(u"Other"_s);
        QDir().mkpath(sync);
        QDir().mkpath(other);
        touch(other + u"/.sync_ffffeeeedddd.db"_s, QByteArray());
        QString cfg = QString::fromUtf8(fixture("nextcloud-sync.cfg"));
        cfg.replace(u"@SYNC@"_s, sync).replace(u"@OTHER@"_s, other);
        const QString cfgPath = dir.filePath(u"nextcloud.cfg"_s);
        touch(cfgPath, cfg.toUtf8());

        const auto accounts = DesktopClient::readConfig(cfgPath);
        QCOMPARE(accounts.size(), 2);
        QCOMPARE(accounts[0].userId, u"alice"_s);
        QCOMPARE(accounts[0].loginName, u"alice@example.com"_s);
        QCOMPARE(accounts[0].folders.size(), 1);
        QCOMPARE(accounts[0].folders[0].localPath, sync + u'/');
        QCOMPARE(accounts[0].folders[0].targetPath, u"/"_s);
        QCOMPARE(accounts[0].folders[0].journalPath, sync + u"/.sync_0123456789ab.db"_s);
        // A folder of a virtual-files account; the journal is found in the folder when the configuration has none.
        QCOMPARE(accounts[1].folders[0].targetPath, u"/Photos/"_s);
        QCOMPARE(accounts[1].folders[0].virtualFilesMode, u"suffix"_s);
        QCOMPARE(accounts[1].folders[0].journalPath, other + u"/.sync_ffffeeeedddd.db"_s);

        // Scheme and trailing slash don't matter; the user does.
        QCOMPARE(DesktopClient::foldersFor(accounts, u"http://cloud.example.com"_s, u"alice"_s).size(), 1);
        QCOMPARE(DesktopClient::foldersFor(accounts, u"https://cloud.example.com"_s, u"alice@example.com"_s).size(), 1);
        QVERIFY(DesktopClient::foldersFor(accounts, u"https://cloud.example.com"_s, u"bob"_s).isEmpty());
        QVERIFY(DesktopClient::foldersFor(accounts, u"https://cloud.example.com/nextcloud"_s, u"alice"_s).isEmpty());
        QVERIFY(DesktopClient::readConfig(dir.filePath(u"missing.cfg"_s)).isEmpty());

        // server-verify: the keys the desktop client 4.x writes for a Login Flow v2 account.
        const auto client4 = DesktopClient::readConfig(QFINDTESTDATA("fixtures/nextcloud-client4.cfg"));
        QCOMPARE(client4.size(), 1);
        QCOMPARE(client4[0].userId, u"bob"_s);
        QCOMPARE(client4[0].loginName, u"bob"_s);
        QCOMPARE(client4[0].displayName, u"Bob Builder"_s);
        QCOMPARE(client4[0].folders.size(), 1);
        QCOMPARE(client4[0].folders[0].localPath, u"/home/bob/Nextcloud/Phone/"_s);
        QCOMPARE(client4[0].folders[0].targetPath, u"/Photos/Phone/"_s);
        QCOMPARE(client4[0].folders[0].journalPath, u"/home/bob/Nextcloud/Phone/.sync_58ba2e2efd47.db"_s);
    }

    void usesOnlyHydratedCurrentCopies()
    {
        QTemporaryDir dir;
        const QString sync = dir.filePath(u"Nextcloud"_s);
        const QString journal = sync + u"/.sync_0123456789ab.db"_s;
        QDir().mkpath(sync);
        {
            Database db(journal);
            db.exec(QString::fromUtf8(fixture("desktop-journal.sql")));
        }
        touch(sync + u"/Photos/IMG_1.jpg"_s);
        touch(sync + u"/Photos/IMG_2.jpg.nextcloud"_s, QByteArray());
        touch(sync + u"/Photos/Big.jpg"_s);
        touch(sync + u"/Photos/Small.jpg"_s);
        touch(sync + u"/Photos/Moved/IMG_9.jpg"_s);

        QCOMPARE(DesktopClient::numericFileId(u"00000042ocinst123"_s), FileId(42));
        QCOMPARE(DesktopClient::numericFileId(u"123456789ocx"_s), FileId(123456789));
        QCOMPARE(DesktopClient::numericFileId(u"ocx"_s), FileId(0));
        const auto entry = DesktopClient::lookup(journal, 42);
        QVERIFY(entry);
        QCOMPARE(entry->path, u"Photos/IMG_1.jpg"_s);
        QCOMPARE(entry->etag, u"etag1"_s);
        QCOMPARE(entry->type, 0);
        QVERIFY(!DesktopClient::lookup(journal, 41));
        QVERIFY(!DesktopClient::lookup(dir.filePath(u"none.db"_s), 42));
        QVERIFY(!QFileInfo::exists(dir.filePath(u"none.db"_s)));
        // An id whose padded form is the prefix of a longer one.
        QCOMPARE(DesktopClient::lookup(journal, 12345678)->path, u"Photos/Small.jpg"_s);
        QCOMPARE(DesktopClient::lookup(journal, 123456789)->path, u"Photos/Big.jpg"_s);

        const DesktopClient::Copies copies({{sync + u'/', u"/"_s, journal, u"off"_s, false}});
        QCOMPARE(copies.localCopy(media(42, u"/Photos/IMG_1.jpg"_s, u"etag1"_s)), sync + u"/Photos/IMG_1.jpg"_s);
        QCOMPARE(copies.localCopy(media(42, u"/Photos/IMG_1.jpg"_s, u"\"etag1\""_s)), sync + u"/Photos/IMG_1.jpg"_s);
        // Another version on the server than synced here.
        QVERIFY(copies.localCopy(media(42, u"/Photos/IMG_1.jpg"_s, u"etag1b"_s)).isEmpty());
        // A placeholder (suffix virtual files) is never used.
        QVERIFY(copies.localCopy(media(43, u"/Photos/IMG_2.jpg"_s, u"etag2"_s)).isEmpty());
        // In the journal, but the file is gone.
        QVERIFY(copies.localCopy(media(44, u"/Photos/IMG_3.jpg"_s, u"etag3"_s)).isEmpty());
        // Moved since the index saw it: the journal's path counts.
        QCOMPARE(copies.localCopy(media(49, u"/Photos/IMG_9.jpg"_s, u"etag9"_s)), sync + u"/Photos/Moved/IMG_9.jpg"_s);
        QCOMPARE(copies.localCopy(media(123456789, u"/Photos/Big.jpg"_s, u"etagbig"_s)), sync + u"/Photos/Big.jpg"_s);
        // Not a file of the user's tree (someone else's photo in a shared album).
        QVERIFY(copies.localCopy(media(42, u"photos/alice/sharedalbums/x/42-IMG_1.jpg"_s, u"etag1"_s)).isEmpty());

        // A sync folder of a sub folder: only paths below it.
        const DesktopClient::Copies photosOnly({{sync + u'/', u"/Other/"_s, journal, u"off"_s, false}});
        QVERIFY(photosOnly.localCopy(media(42, u"/Photos/IMG_1.jpg"_s, u"etag1"_s)).isEmpty());
        QVERIFY(DesktopClient::Copies().localCopy(media(42, u"/Photos/IMG_1.jpg"_s, u"etag1"_s)).isEmpty());
        QVERIFY(DesktopClient::isPlaceholderName(u"a.jpg.owncloud"_s));
        QVERIFY(!DesktopClient::isHydrated(sync + u"/Photos/IMG_3.jpg"_s));
    }

    void usesCopiesWhileTheClientHoldsItsJournal()
    {
        // server-verify: the running desktop client keeps its journal in EXCLUSIVE locking mode, so no other process
        // can read it; the server path then maps to the local path, with the index's size and modification time.
        QTemporaryDir dir;
        const QString sync = dir.filePath(u"Nextcloud"_s);
        const QString journal = sync + u"/.sync_0123456789ab.db"_s;
        QDir().mkpath(sync);
        Database client(journal);
        client.exec(QString::fromUtf8(fixture("desktop-journal.sql")));
        client.exec(u"PRAGMA locking_mode = EXCLUSIVE"_s);
        client.exec(u"UPDATE metadata SET md5 = md5"_s); // takes the exclusive lock and keeps it
        touch(sync + u"/Photos/IMG_1.jpg"_s, QByteArray("12345"));
        const double mtime = 1'700'000'042;
        QFile file(sync + u"/Photos/IMG_1.jpg"_s);
        QVERIFY(file.open(QIODevice::ReadWrite));
        QVERIFY(file.setFileTime(QDateTime::fromSecsSinceEpoch(qint64(mtime), QTimeZone::UTC), QFileDevice::FileModificationTime));
        file.close();

        QVERIFY(!DesktopClient::lookup(journal, 42)); // locked
        const DesktopClient::Copies copies({{sync + u'/', u"/"_s, journal, u"off"_s, false}});
        MediaItem item = media(42, u"/Photos/IMG_1.jpg"_s, u"etag1"_s);
        item.size = 5;
        QCOMPARE(item.modifiedAt, mtime);
        QCOMPARE(copies.localCopy(item), sync + u"/Photos/IMG_1.jpg"_s);
        // Another size or time: another version than the index's.
        item.size = 6;
        QVERIFY(copies.localCopy(item).isEmpty());
        item.size = 5;
        item.modifiedAt = mtime + 60;
        QVERIFY(copies.localCopy(item).isEmpty());
        // A sync folder of a sub folder maps below its target.
        const DesktopClient::Copies sub({{sync + u"/Photos/"_s, u"/Pictures/Phone/"_s, journal, u"off"_s, false}});
        MediaItem below = media(42, u"/Pictures/Phone/IMG_1.jpg"_s, u"etag1"_s);
        below.size = 5;
        below.modifiedAt = mtime;
        QCOMPARE(sub.localCopy(below), sync + u"/Photos/IMG_1.jpg"_s);
        // Not there locally.
        QVERIFY(copies.localCopy(media(43, u"/Photos/IMG_2.jpg"_s, u"etag2"_s)).isEmpty());
    }

    void parsesShareeSearchResults()
    {
        const auto ocs = QJsonDocument::fromJson(fixture("sharees.json")).object().value(u"ocs").toObject();
        const auto sharees = net::ShareeSearch::parse(ocs.value(u"data"), u"admin"_s);
        // Exact matches first, each once; the user and other share types are left out.
        QCOMPARE(sharees.size(), size_t(3));
        QCOMPARE(sharees[0].id, u"anna"_s);
        QCOMPARE(sharees[0].label, u"Anna Example"_s);
        QCOMPARE(sharees[0].detail, u"anna@example.com"_s);
        QCOMPARE(sharees[1].id, u"qt-share-test"_s);
        QVERIFY(!sharees[1].isGroup);
        QCOMPARE(sharees[2].id, u"family"_s);
        QVERIFY(sharees[2].isGroup);
        QCOMPARE(sharees[2].collaborator().type, Collaborator::Kind::Group);
        QVERIFY(net::ShareeSearch::parse(QJsonValue(), u"admin"_s).empty());

        const net::PublicAlbumApi publicAlbum(QUrl(u"https://cloud.example.com/nc"_s), u"Tok123"_s);
        QCOMPARE(publicAlbum.albumUrl().toString(), u"https://cloud.example.com/nc/remote.php/dav/photospublic/Tok123/"_s);
        QCOMPARE(publicAlbum.connection().authorizationHeader(), QByteArray("Basic ") + QByteArray("Tok123:").toBase64());
        QCOMPARE(publicAlbum.originalUrl(u"42-IMG 1.jpg"_s).toString(QUrl::FullyEncoded),
                 u"https://cloud.example.com/nc/remote.php/dav/photospublic/Tok123/42-IMG%201.jpg"_s);
    }
};

QTEST_GUILESS_MAIN(TestOffline)
#include "test_offline.moc"
