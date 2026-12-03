// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// photographer: ratings and flags from the culling tags of the index, the grid's ratings filter, marks from the import
// window, similar-photo prints and Insights' facts in the account database (schema migration 6).

#include "store/AccountStore.h"
#include "store/CullStore.h"
#include "store/DiscoverStore.h"
#include "net/InsightsApi.h"

#include <QFile>

#include <QTemporaryDir>
#include <QTest>

using namespace ncp;
using namespace ncp::store;
using namespace ncp::domain;
using namespace Qt::StringLiterals;

static MediaItem item(FileId id, double time, MediaKind kind = MediaKind::Image)
{
    MediaItem m;
    m.fileId = id;
    m.name = u"IMG_%1.jpg"_s.arg(id);
    m.path = u"/Photos/"_s + m.name;
    m.mimeType = kind == MediaKind::Video ? u"video/mp4"_s : u"image/jpeg"_s;
    m.kind = kind;
    m.etag = u"e"_s + QString::number(id);
    m.capturedAt = time;
    m.modifiedAt = time;
    m.size = 1000 + id;
    return m;
}

static QList<FileId> ids(const std::vector<GridItem> &items)
{
    QList<FileId> result;
    for (const auto &i : items)
        result.append(i.fileId);
    return result;
}

class TestCullStore : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void init()
    {
        m_dir = std::make_unique<QTemporaryDir>();
        m_store = std::make_unique<AccountStore>(m_dir->filePath(u"library.sqlite"_s));
        m_store->migrate();
        m_store->upsert({item(1, 100), item(2, 200), item(3, 300), item(4, 400), item(5, 500), item(6, 600, MediaKind::Video)});
        DiscoverStore labels(*m_store);
        // Tags as the server has them: "pick" in lower case (reused), a second three-star tag of another device.
        labels.mergeTags({{10, u"★★★"_s}, {11, u"pick"_s}, {12, u"Rejected"_s}, {13, u"★"_s}, {14, u"Holiday"_s}, {15, u"★★★★★"_s}});
        labels.addTagMember(10, 1); // 1: ★★★ + pick
        labels.addTagMember(11, 1);
        labels.addTagMember(12, 2); // 2: rejected
        labels.addTagMember(12, 3); // 3: rejected and picked → picked
        labels.addTagMember(11, 3);
        labels.addTagMember(13, 4); // 4: ★ and ★★★★★ → 5 stars
        labels.addTagMember(15, 4);
        labels.addTagMember(14, 5); // 5: another tag only
    }

    void migrationSix()
    {
        QCOMPARE(m_store->db().userVersion(), AccountStore::schemaVersion);
        QVERIFY(AccountStore::schemaVersion >= 6);
        for (const auto &table : {u"cullPendingMark"_s, u"similarPrint"_s, u"insightsExif"_s})
            QVERIFY(m_store->db().scalar(u"SELECT count(*) FROM sqlite_master WHERE name = ?"_s, {table}).value().toInt() == 1);
    }

    void marksFollowTheTags()
    {
        CullStore cull(*m_store);
        const auto marks = cull.marks();
        QCOMPARE(marks.size(), 4);
        QVERIFY(marks.value(1) == CullMark(3, CullFlag::Pick));
        QVERIFY(marks.value(2) == CullMark(0, CullFlag::Reject));
        QVERIFY(marks.value(3) == CullMark(0, CullFlag::Pick));
        QCOMPARE(marks.value(4).rating, 5);
        QVERIFY(!marks.contains(5));
        const auto tags = cull.cullingTags({1, 5});
        QCOMPARE(tags.value(1).size(), 2);
        QVERIFY(!tags.contains(5));
        const auto known = cull.knownTags();
        QCOMPARE(known.value(u"Pick"_s).id, qint64(11));
        QCOMPARE(known.value(u"★★★"_s).id, qint64(10));
        QVERIFY(!known.contains(u"★★"_s));
    }

    void gridFilterIsAConditionOfTheQuery()
    {
        auto grid = [&](const QString &cull) {
            MediaFilter filter;
            filter.cull = cull;
            return ids(m_store->gridItems(filter));
        };
        QCOMPARE(grid(u"all"_s), (QList<FileId>{6, 5, 4, 3, 2, 1}));
        QCOMPARE(grid(u"picks"_s), (QList<FileId>{3, 1}));
        QCOMPARE(grid(u"rejected"_s), (QList<FileId>{2}));
        QCOMPARE(grid(u"notRejected"_s), (QList<FileId>{6, 5, 4, 3, 1}));
        QCOMPARE(grid(u"unflagged"_s), (QList<FileId>{6, 5, 4}));
        QCOMPARE(grid(u"rating:3"_s), (QList<FileId>{4, 1}));
        QCOMPARE(grid(u"rating:4"_s), (QList<FileId>{4}));
        QCOMPARE(grid(u"unrated"_s), (QList<FileId>{6, 5, 3, 2}));
        // Combined with the other conditions of the grid.
        MediaFilter filter;
        filter.kind = MediaFilter::Kind::Videos;
        filter.cull = u"notRejected"_s;
        QCOMPARE(ids(m_store->gridItems(filter)), (QList<FileId>{6}));
        QVERIFY(AccountStore::tablesFor(filter).contains(u"tagItem"_s));
        QVERIFY(!AccountStore::tablesFor(MediaFilter()).contains(u"tagItem"_s));
        QCOMPARE(CullStore(*m_store).items(CullFilter{CullFilter::Kind::Rejected}), (QList<FileId>{2}));
    }

    void importMarksWaitForTheirFiles()
    {
        CullStore cull(*m_store);
        cull.setPendingMark(u"device:card"_s, u"DCIM/100/IMG_1.JPG"_s, CullMark(4));
        cull.setPendingMark(u"device:card"_s, u"DCIM/100/IMG_2.JPG"_s, CullMark(0, CullFlag::Reject));
        cull.setPendingMark(u"device:card"_s, u"DCIM/100/IMG_2.JPG"_s, CullMark()); // cleared again
        QCOMPARE(cull.pendingMarks().size(), size_t(1));
        QVERIFY(!cull.uploadedFile(u"device:card"_s, u"DCIM/100/IMG_1.JPG"_s));
        // The backup ledger knows the server path; the index the file there.
        m_store->db().run(u"INSERT INTO backupFile (sourceId, relativePath, size, mtime, state, serverPath, updatedAt) "
                          u"VALUES ('device:card', 'DCIM/100/IMG_1.JPG', 1, 1, 'uploaded', '/Photos/IMG_3.jpg', 1)"_s);
        QCOMPARE(cull.uploadedFile(u"device:card"_s, u"DCIM/100/IMG_1.JPG"_s).value_or(0), FileId(3));
        cull.removePendingMark(u"device:card"_s, u"DCIM/100/IMG_1.JPG"_s);
        QVERIFY(cull.pendingMarks().empty());
    }

    void printsArePerVersion()
    {
        CullStore cull(*m_store);
        QCOMPARE(cull.printProgress(), std::make_pair(0, 5));
        QCOMPARE(cull.photosWithoutPrint(10).size(), size_t(5)); // the video is left out
        SimilarPrint print;
        print.dhash = 0xF0F0F0F0F0F0F0F0ull;
        print.phash = 0x8000000000000001ull;
        print.histogram[3] = 65535;
        print.sharpness = 42;
        cull.savePrint(1, u"e1"_s, print);
        cull.savePrint(2, u"e2"_s, std::nullopt); // could not be analysed
        QCOMPARE(cull.printProgress(), std::make_pair(2, 5));
        QCOMPARE(cull.print(1).value(), print);
        QVERIFY(!cull.print(2));
        QCOMPARE(cull.prints().size(), size_t(1));
        // A new version (another ETag) needs a new print.
        auto changed = item(1, 100);
        changed.etag = u"e1b"_s;
        m_store->upsert({changed});
        QVERIFY(!cull.print(1));
        QCOMPARE(cull.photosWithoutPrint(10).size(), size_t(4));
        m_store->removeItems({2});
        cull.prunePrints();
        QCOMPARE(m_store->db().scalar(u"SELECT count(*) FROM similarPrint"_s).value().toInt(), 1);
    }

    void exifFactsArePerVersion()
    {
        CullStore cull(*m_store);
        QCOMPARE(cull.exifProgress(), std::make_pair(0, 5));
        ExifFacts facts;
        facts.camera = u"Nikon D700"_s;
        facts.focalLength = 35;
        facts.iso = 200;
        facts.hour = 9;
        cull.saveExif(1, u"e1"_s, facts);
        cull.saveExif(2, u"e2"_s, ExifFacts());
        QCOMPARE(cull.exif(1).value(), facts);
        QVERIFY(cull.exif(2).value().isEmpty());
        QCOMPARE(cull.exifProgress(), std::make_pair(2, 5));
        QCOMPARE(cull.photosWithoutExif(10).size(), size_t(3));
        const auto rows = cull.insightsRows();
        QCOMPARE(rows.size(), size_t(2));
        // Row of photo 1 carries its culling mark (★★★ + Pick).
        const auto first = std::find_if(rows.begin(), rows.end(), [](const auto &r) { return r.first == 1; });
        QVERIFY(first->second.mark == CullMark(3, CullFlag::Pick));
        // Facts of photos that left the index are pruned.
        m_store->removeItems({2});
        cull.pruneExif();
        QCOMPARE(m_store->db().scalar(u"SELECT count(*) FROM insightsExif"_s).value().toInt(), 1);
    }

    void exifFromTheServer()
    {
        QFile file(QFINDTESTDATA(u"fixtures/multistatus-exif.xml"_s));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto resources = dav::parseMultiStatus(file.readAll());
        QVERIFY(resources && resources->size() == 2);
        const auto tags = net::InsightsParser::exifTags(resources->at(0));
        QCOMPARE(tags.value(u"Model"_s), u"NIKON D700"_s);
        QCOMPARE(tags.value(u"FNumber"_s), u"2/1"_s);
        QVERIFY(!tags.contains(u"MakerNote"_s)); // base64 values are left out
        const auto facts = ExifFacts::parse(tags);
        QCOMPARE(facts.camera.value(), u"Nikon D700"_s);
        QCOMPARE(facts.hour.value(), 5);
        // A PNG: no EXIF at all, so empty facts.
        QVERIFY(ExifFacts::parse(net::InsightsParser::exifTags(resources->at(1))).isEmpty());
        // The request asks for the files by id anywhere in the user's files.
        net::ServerConnection connection(QUrl(u"https://cloud.example.com"_s), u"alice"_s, u"alice"_s, u"secret"_s);
        const QString body = QString::fromUtf8(net::InsightsParser::search(connection, {1, 2}).body());
        QVERIFY(body.contains(u"/files/alice"_s));
        QVERIFY(body.contains(u"metadata-photos-exif"_s));
        QCOMPARE(body.count(u"<d:literal>"_s), 2);
    }

private:
    std::unique_ptr<QTemporaryDir> m_dir;
    std::unique_ptr<AccountStore> m_store;
};

QTEST_GUILESS_MAIN(TestCullStore)
#include "test_cull_store.moc"
