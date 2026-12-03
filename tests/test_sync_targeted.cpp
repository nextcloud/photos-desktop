// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// memory-perf: the targeted sync walk (Apple §22.4.2): listings, the folder tree, which walk.

#include "net/Dav.h"
#include "net/SyncListing.h"
#include "store/AccountStore.h"
#include "store/SyncFolderTree.h"

#include <QFile>
#include <QTemporaryDir>
#include <QTest>

using namespace ncp;
using namespace ncp::store;
using namespace Qt::StringLiterals;

static QByteArray fixture(const char *name)
{
    QFile file(QFINDTESTDATA(QString::fromLatin1("fixtures/") + QString::fromLatin1(name)));
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

static MediaItem item(FileId id, const QString &path, const QString &etag = {})
{
    MediaItem m;
    m.fileId = id;
    m.path = path;
    m.name = path.section(u'/', -1);
    m.mimeType = u"image/jpeg"_s;
    m.kind = MediaKind::Image;
    m.etag = etag.isEmpty() ? u"e"_s + QString::number(id) : etag;
    m.capturedAt = 1000 + double(id);
    m.modifiedAt = m.capturedAt.value_or(0);
    return m;
}

static net::SyncFolderEntry file(FileId id, const QString &path, const QString &etag = {})
{
    return {path, false, etag.isEmpty() ? u"e"_s + QString::number(id) : etag, id, u"image/jpeg"_s};
}

static net::SyncFolderEntry folder(const QString &path, const QString &etag)
{
    return {path, true, etag, std::nullopt, {}};
}

static const QStringList types{u"image/jpeg"_s};

class TestSyncTargeted : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void init()
    {
        m_dir = std::make_unique<QTemporaryDir>();
        m_store = std::make_unique<AccountStore>(m_dir->filePath(u"library.sqlite"_s));
        m_store->migrate();
    }

    void listingsAreParsed()
    {
        const net::ServerConnection connection(QUrl(u"https://c.example"_s), u"alice"_s, u"alice"_s, u"x"_s);
        const auto resources = dav::parseMultiStatus(fixture("multistatus-folder.xml"));
        QVERIFY(resources);
        const auto listing = net::SyncListing::parseListing(*resources, connection, u"/Photos"_s);
        QCOMPARE(listing.etag, u"root"_s); // the folder itself, quotes gone
        QCOMPARE(listing.children.size(), size_t(5));
        QCOMPARE(listing.children[0].path, u"/Photos/Zebra"_s); // no trailing slash
        QVERIFY(listing.children[0].isFolder);
        QCOMPARE(listing.children[0].etag, u"z"_s);
        QCOMPARE(listing.children[1].path, u"/Photos/2024 Summer"_s);
        QCOMPARE(listing.children[4].path, u"/Photos/IMG_1.jpg"_s);
        QVERIFY(!listing.children[4].isFolder);
        QCOMPARE(listing.children[4].fileId, std::optional<FileId>(15));
        // As a SEARCH answer: the folders below the root, not the root and not the file.
        const auto folders = net::SyncListing::parseFolders(*resources, connection, u"/Photos/"_s);
        QCOMPARE(folders.size(), size_t(4));
        QVERIFY(std::all_of(folders.begin(), folders.end(), [](const auto &f) { return f.isFolder; }));
    }

    void whichWalk()
    {
        using W = SyncFolderTree::Walk;
        SyncFolderTree::State state{true, false, std::nullopt, 10'000};
        const double now = 20'000;
        QCOMPARE(SyncFolderTree::choose(0, true, state, now, 3600), W::Targeted); // a periodic sync after a change
        QCOMPARE(SyncFolderTree::choose(1, true, state, now, 3600), W::Targeted); // opened
        QCOMPARE(SyncFolderTree::choose(2, true, state, now, 3600), W::Targeted); // refresh after a change
        QCOMPARE(SyncFolderTree::choose(2, false, state, now, 3600), W::Full);    // refresh without one: look at all
        QCOMPARE(SyncFolderTree::choose(3, true, state, now, 3600), W::Full);     // Sync now
        auto noTree = state;
        noTree.treeMatches = false;
        QCOMPARE(SyncFolderTree::choose(0, true, noTree, now, 3600), W::Full);
        auto running = state;
        running.fullWalkRunning = true;
        QCOMPARE(SyncFolderTree::choose(0, true, running, now, 3600), W::Full);
        auto suspected = state;
        suspected.suspectedMassDelete = now - 100;
        QCOMPARE(SyncFolderTree::choose(0, true, suspected, now, 3600), W::Targeted); // not yet the confirming walk
        suspected.suspectedMassDelete = now - 4000;
        QCOMPARE(SyncFolderTree::choose(0, true, suspected, now, 3600), W::Full);
        auto old = state;
        old.lastFullWalk = now - SyncFolderTree::fullWalkInterval - 1; // at least once a day a full walk
        QCOMPARE(SyncFolderTree::choose(0, true, old, now, 3600), W::Full);
    }

    void aFullWalkLeavesTheTree()
    {
        SyncFolderTree tree(*m_store);
        QVERIFY(!tree.state(u"/Photos"_s).treeMatches);
        tree.storeSnapshot(std::vector<std::pair<QString, QString>>{{u"/Photos"_s, u"r1"_s}, {u"/Photos/A"_s, u"a1"_s}}, u"/Photos"_s);
        QVERIFY(!tree.state(u"/Photos"_s).treeMatches); // only when the walk is through
        tree.finishFullWalk(u"/Photos"_s, 5000);
        const auto state = tree.state(u"/Photos"_s);
        QVERIFY(state.treeMatches);
        QCOMPARE(state.lastFullWalk, 5000.0);
        // Another walk's snapshot does not become the tree; a server without the folder SEARCH has none.
        tree.storeSnapshot(std::nullopt, u"/Photos"_s);
        tree.finishFullWalk(u"/Photos"_s, 6000);
        QVERIFY(!tree.state(u"/Photos"_s).treeMatches);
    }

    void aTargetedWalkFindsDeletesMovesAndGoneFolders()
    {
        // The index and the tree as the last full walk left them:
        // /Photos (r1): 1   /Photos/A (a1): 2, 3   /Photos/B (b1): 4   /Photos/B/Deep (d1): 5   /Photos/C (c1): 6
        m_store->upsert({item(1, u"/Photos/one.jpg"_s), item(2, u"/Photos/A/two.jpg"_s), item(3, u"/Photos/A/three.jpg"_s),
                         item(4, u"/Photos/B/four.jpg"_s), item(5, u"/Photos/B/Deep/five.jpg"_s), item(6, u"/Photos/C/six.jpg"_s)});
        SyncFolderTree tree(*m_store);
        tree.storeSnapshot(std::vector<std::pair<QString, QString>>{{u"/Photos"_s, u"r1"_s},
                                                                    {u"/Photos/A"_s, u"a1"_s},
                                                                    {u"/Photos/B"_s, u"b1"_s},
                                                                    {u"/Photos/B/Deep"_s, u"d1"_s},
                                                                    {u"/Photos/C"_s, u"c1"_s}},
                           u"/Photos"_s);
        tree.finishFullWalk(u"/Photos"_s, 1000);

        // On the server: three.jpg deleted from A, two.jpg moved from A to C, B removed with everything in it, a new
        // file in the root. Unchanged: nothing (every changed folder's ETag changed, and the root's).
        tree.beginTargeted({{u"/Photos"_s, u"r2"_s}}, u"/Photos"_s);
        QCOMPARE(tree.nextQueued(), std::optional(u"/Photos"_s));
        net::SyncFolderListing root{u"r2"_s,
                                    {file(1, u"/Photos/one.jpg"_s), file(7, u"/Photos/seven.jpg"_s), folder(u"/Photos/A"_s, u"a2"_s),
                                     folder(u"/Photos/C"_s, u"c2"_s)}};
        QCOMPARE(tree.filesToRefresh(root, {}, types), QList<FileId>{7}); // the new one, not the unchanged one
        tree.recordListing(u"/Photos"_s, root);
        // B is gone: its rows (also those deeper down) are missing; A and C changed and are listed next.
        QCOMPARE(tree.missing(), (QList<FileId>{4, 5}));
        QCOMPARE(tree.nextQueued(), std::optional(u"/Photos/A"_s));
        tree.recordListing(u"/Photos/A"_s, {u"a2"_s, {}});
        QCOMPARE(tree.nextQueued(), std::optional(u"/Photos/C"_s));
        net::SyncFolderListing c{u"c2"_s, {file(6, u"/Photos/C/six.jpg"_s), file(2, u"/Photos/C/two.jpg"_s)}};
        // The moved file is read again (its path differs) and is not missing.
        QCOMPARE(tree.filesToRefresh(c, {}, types), QList<FileId>{2});
        QCOMPARE(tree.filesToRefresh(c, {2}, types), QList<FileId>{}); // not while an operation waits for it
        tree.recordListing(u"/Photos/C"_s, c);
        QCOMPARE(tree.nextQueued(), std::nullopt);
        auto missing = tree.missing();
        std::sort(missing.begin(), missing.end());
        QCOMPARE(missing, (QList<FileId>{3, 4, 5}));
        QVERIFY(!tree.finishTargeted(2000));
        QCOMPARE(tree.missing(), QList<FileId>{});

        // The next walk: the tree has the new ETags; an unchanged root queues nothing.
        tree.beginTargeted({{u"/Photos"_s, u"r2"_s}}, u"/Photos"_s);
        QCOMPARE(tree.nextQueued(), std::nullopt);
        tree.finishTargeted(3000);
        // Only C changed: A is not listed again.
        tree.beginTargeted({{u"/Photos"_s, u"r3"_s}}, u"/Photos"_s);
        tree.recordListing(u"/Photos"_s, {u"r3"_s, {file(1, u"/Photos/one.jpg"_s), folder(u"/Photos/A"_s, u"a2"_s), folder(u"/Photos/C"_s, u"c3"_s)}});
        QCOMPARE(tree.nextQueued(), std::optional(u"/Photos/C"_s));
    }

    void foldersThatCannotBeListed()
    {
        m_store->upsert({item(1, u"/Photos/Ext/one.jpg"_s), item(2, u"/Photos/Gone/two.jpg"_s)});
        SyncFolderTree tree(*m_store);
        tree.storeSnapshot(std::vector<std::pair<QString, QString>>{{u"/Photos"_s, u"r1"_s}, {u"/Photos/Ext"_s, u"x1"_s}, {u"/Photos/Gone"_s, u"g1"_s}},
                           u"/Photos"_s);
        tree.finishFullWalk(u"/Photos"_s, 1000);
        tree.beginTargeted({{u"/Photos"_s, u"r2"_s}}, u"/Photos"_s);
        tree.recordListing(u"/Photos"_s, {u"r2"_s, {folder(u"/Photos/Ext"_s, u"x2"_s), folder(u"/Photos/Gone"_s, u"g2"_s)}});
        // An external storage that is not mounted (503): nothing below it is missing, and the walk owes another one
        // that lists it and every folder above it again.
        QCOMPARE(tree.nextQueued(), std::optional(u"/Photos/Ext"_s));
        tree.folderUnavailable(u"/Photos/Ext"_s);
        // Gone since its parent was listed (404): what was below it is missing.
        QCOMPARE(tree.nextQueued(), std::optional(u"/Photos/Gone"_s));
        tree.folderGone(u"/Photos/Gone"_s);
        QCOMPARE(tree.missing(), QList<FileId>{2});
        QVERIFY(tree.finishTargeted(2000)); // incomplete
        tree.beginTargeted({{u"/Photos"_s, u"r2"_s}}, u"/Photos"_s);
        QCOMPARE(tree.nextQueued(), std::optional(u"/Photos"_s)); // its ETag was forgotten: listed again
    }

    void aWalkGoesOnWhereItWasCutOff()
    {
        m_store->upsert({item(1, u"/Photos/A/one.jpg"_s)});
        SyncFolderTree tree(*m_store);
        tree.storeSnapshot(std::vector<std::pair<QString, QString>>{{u"/Photos"_s, u"r1"_s}, {u"/Photos/A"_s, u"a1"_s}}, u"/Photos"_s);
        tree.finishFullWalk(u"/Photos"_s, 1000);
        tree.beginTargeted({{u"/Photos"_s, u"r2"_s}}, u"/Photos"_s);
        tree.recordListing(u"/Photos"_s, {u"r2"_s, {folder(u"/Photos/A"_s, u"a2"_s)}});
        // Cut off here (quit, offline). The next sync's walk goes on from the queue, even with yet another root ETag.
        SyncFolderTree again(*m_store);
        again.beginTargeted({{u"/Photos"_s, u"r3"_s}}, u"/Photos"_s);
        QCOMPARE(again.nextQueued(), std::optional(u"/Photos/A"_s));
    }

    void rootRangesAndPaths()
    {
        QCOMPARE(SyncFolderTree::range(u"/Photos"_s), std::pair(u"/Photos/"_s, u"/Photos0"_s));
        QCOMPARE(SyncFolderTree::range(u"/"_s), std::pair(u"/"_s, u"0"_s));
        QCOMPARE(SyncFolderTree::child(u"/"_s, u"Photos"_s), u"/Photos"_s);
        QCOMPARE(SyncFolderTree::parent(u"/Photos/A"_s), u"/Photos"_s);
        QCOMPARE(SyncFolderTree::parent(u"/Photos"_s), u"/"_s);
        // A folder whose name begins like another's is not below it.
        m_store->upsert({item(1, u"/Photos/A/one.jpg"_s), item(2, u"/Photos/AB/two.jpg"_s)});
        SyncFolderTree tree(*m_store);
        tree.folderGone(u"/Photos/A"_s);
        QCOMPARE(tree.missing(), QList<FileId>{1});
    }

    void foldersWithCharactersOutsideTheBmp()
    {
        // SQLite's substr() counts characters; "🇩🇪" is two of them but four UTF-16 units. A shifted offset took the
        // file in the unchanged subfolder "Ab" for one directly in the folder (missing) and the removed subfolder
        // "Gone" for "ne" (its files kept).
        const QString trip = u"/Photos/🇩🇪 Trip"_s;
        m_store->upsert({item(1, trip + u"/one.jpg"_s), item(2, trip + u"/Ab/x.jpg"_s), item(3, trip + u"/Gone/y.jpg"_s)});
        SyncFolderTree tree(*m_store);
        tree.storeSnapshot(std::vector<std::pair<QString, QString>>{{u"/Photos"_s, u"r1"_s},
                                                                    {trip, u"t1"_s},
                                                                    {trip + u"/Ab"_s, u"ab1"_s},
                                                                    {trip + u"/Gone"_s, u"g1"_s}},
                           u"/Photos"_s);
        tree.finishFullWalk(u"/Photos"_s, 1000);
        tree.beginTargeted({{u"/Photos"_s, u"r2"_s}}, u"/Photos"_s);
        tree.recordListing(u"/Photos"_s, {u"r2"_s, {folder(trip, u"t2"_s)}});
        QCOMPARE(tree.nextQueued(), std::optional(trip));
        tree.recordListing(trip, {u"t2"_s, {file(1, trip + u"/one.jpg"_s), folder(trip + u"/Ab"_s, u"ab1"_s)}});
        QCOMPARE(tree.missing(), QList<FileId>{3});
        QCOMPARE(tree.nextQueued(), std::nullopt); // "Ab" is unchanged
    }

private:
    std::unique_ptr<QTemporaryDir> m_dir;
    std::unique_ptr<AccountStore> m_store;
};

QTEST_MAIN(TestSyncTargeted)
#include "test_sync_targeted.moc"
