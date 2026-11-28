// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Search with filter chips, the vocabulary, memory rows and smart albums in the account database (SPEC §7.7, §7.12).

#include "store/AccountStore.h"
#include "store/DiscoverStore.h"

#include <QJsonDocument>
#include <QTemporaryDir>
#include <QTest>

using namespace ncp;
using namespace ncp::store;
using ncp::domain::SearchFilter;
using namespace Qt::StringLiterals;

static MediaItem item(FileId id, double time, const QString &name, const QString &place = {}, bool favorite = false,
                      MediaKind kind = MediaKind::Image, const QString &mime = u"image/jpeg"_s)
{
    MediaItem m;
    m.fileId = id;
    m.path = u"/Photos/"_s + name;
    m.name = name;
    m.mimeType = kind == MediaKind::Video ? u"video/mp4"_s : mime;
    m.kind = kind;
    m.etag = u"e"_s + QString::number(id);
    m.capturedAt = time;
    m.modifiedAt = time;
    m.place = place;
    m.isFavorite = favorite;
    return m;
}

static QList<FileId> ids(const std::vector<GridItem> &items)
{
    QList<FileId> result;
    for (const auto &i : items)
        result.append(i.fileId);
    return result;
}

class TestDiscoverStore : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void init()
    {
        m_dir = std::make_unique<QTemporaryDir>();
        m_store = std::make_unique<AccountStore>(m_dir->filePath(u"library.sqlite"_s));
        m_store->migrate();
        // 2019: two in Lisbon (one a favourite video), one in Porto; 2020: one in Lisbon (HEIC), one RAW.
        const double y2019 = 1'546'300'800; // 2019-01-01 UTC
        const double y2020 = 1'577'836'800; // 2020-01-01 UTC
        auto archived = item(6, y2019 + 99, u"hidden.jpg"_s, u"Lisbon"_s);
        archived.isArchived = true;
        m_store->upsert({item(1, y2019 + 1000, u"beach.jpg"_s, u"Lisbon"_s),
                         item(2, y2019 + 2000, u"clip.mp4"_s, u"Lisbon"_s, true, MediaKind::Video),
                         item(3, y2019 + 3000, u"tram.jpg"_s, u"Porto"_s),
                         item(4, y2020 + 1000, u"IMG_4.HEIC"_s, u"Lisbon"_s, false, MediaKind::Image, u"image/heic"_s),
                         item(5, y2020 + 2000, u"DSC_5.NEF"_s, {}, false, MediaKind::Image, u"image/x-dcraw"_s), archived});
        m_2019 = SearchFilter::dateRange(y2019, y2020, u"2019"_s);
    }

    void chipsAreAndedBetweenKindsAndOredWithin()
    {
        auto &db = m_store->db();
        QCOMPARE(ids(Discover::searchItems(db, {SearchFilter::place(u"Lisbon"_s)})), (QList<FileId>{4, 2, 1}));
        QCOMPARE(ids(Discover::searchItems(db, {SearchFilter::place(u"Lisbon"_s), m_2019})), (QList<FileId>{2, 1}));
        QCOMPARE(ids(Discover::searchItems(db, {SearchFilter::place(u"Lisbon"_s), SearchFilter::place(u"Porto"_s), m_2019})),
                 (QList<FileId>{3, 2, 1}));
        QCOMPARE(ids(Discover::searchItems(db, {SearchFilter::favorites()})), QList<FileId>{2});
        QCOMPARE(ids(Discover::searchItems(db, {SearchFilter::videos()})), QList<FileId>{2});
        QCOMPARE(ids(Discover::searchItems(db, {SearchFilter::photos(), m_2019})), (QList<FileId>{3, 1}));
        QCOMPARE(ids(Discover::searchItems(db, {SearchFilter::fileType(u"heic"_s)})), QList<FileId>{4});
        QCOMPARE(ids(Discover::searchItems(db, {SearchFilter::fileType(u"raw"_s)})), QList<FileId>{5});
        QCOMPARE(ids(Discover::searchItems(db, {SearchFilter::text(u"tram"_s)})), QList<FileId>{3});
        // The archive never shows up.
        QVERIFY(!ids(Discover::searchItems(db, {SearchFilter::text(u"hidden"_s)})).contains(6));
    }

    void throughTheGridQuery()
    {
        MediaFilter filter;
        filter.source = MediaFilter::Source::Query;
        filter.key = QString::fromUtf8(QJsonDocument(SearchFilter::toJson({SearchFilter::place(u"Porto"_s)})).toJson());
        QCOMPARE(ids(m_store->gridItems(filter)), QList<FileId>{3});
        QVERIFY(AccountStore::tablesFor(filter).contains(u"tagItem"_s));
    }

    void vocabularyAndMemoryRows()
    {
        const auto v = Discover::vocabulary(m_store->db());
        QCOMPARE(v.places, (QStringList{u"Lisbon"_s, u"Porto"_s}));
        QCOMPARE(Discover::memoryItems(m_store->db()).size(), size_t(5));
        const auto years = Discover::years(m_store->db());
        QCOMPARE(years.size(), 2);
        QVERIFY(years.first().first >= years.last().first);
    }

    void smartAlbumsOnThisDevice()
    {
        auto &db = m_store->db();
        QCOMPARE(db.userVersion(), AccountStore::schemaVersion);
        const QString id = Discover::addSmartAlbum(db, u"Lisbon 2019"_s, {SearchFilter::place(u"Lisbon"_s), m_2019});
        const auto all = Discover::smartAlbums(db);
        QCOMPARE(all.size(), size_t(1));
        QCOMPARE(all[0].name, u"Lisbon 2019"_s);
        QCOMPARE(all[0].filters, (QList{SearchFilter::place(u"Lisbon"_s), m_2019}));
        Discover::renameSmartAlbum(db, id, u"Lisboa"_s);
        QCOMPARE(Discover::smartAlbum(db, id)->name, u"Lisboa"_s);
        Discover::removeSmartAlbum(db, id);
        QVERIFY(Discover::smartAlbums(db).empty());
    }

private:
    std::unique_ptr<QTemporaryDir> m_dir;
    std::unique_ptr<AccountStore> m_store;
    SearchFilter m_2019;
};

QTEST_GUILESS_MAIN(TestDiscoverStore)
#include "test_discover_store.moc"
