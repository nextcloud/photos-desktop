// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Smart album rules over the account database, folder rules with their log, and the library import journal
// (Apple §15.7, §16.4).

#include "store/AccountStore.h"
#include "store/OrganizeStore.h"
#include "store/SearchStore.h"

#include <QDateTime>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QTest>

using namespace ncp;
using namespace ncp::store;
using ncp::domain::SearchFilter;
using ncp::domain::SmartCondition;
using ncp::domain::SmartRule;
using namespace Qt::StringLiterals;

static MediaItem item(FileId id, double time, const QString &path, const QString &place = {}, bool favorite = false,
                      MediaKind kind = MediaKind::Image)
{
    MediaItem m;
    m.fileId = id;
    m.path = path;
    m.name = path.section(u'/', -1);
    m.mimeType = kind == MediaKind::Video ? u"video/mp4"_s : u"image/jpeg"_s;
    m.kind = kind;
    m.etag = u"e"_s + QString::number(id);
    m.capturedAt = time;
    m.modifiedAt = time;
    m.uploadedAt = time;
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

static SmartCondition text(SmartCondition::Type type, const QString &value, bool negated = false)
{
    SmartCondition c{type, value};
    c.negated = negated;
    return c;
}

class TestOrganizeStore : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void init()
    {
        m_dir = std::make_unique<QTemporaryDir>();
        m_store = std::make_unique<AccountStore>(m_dir->filePath(u"library.sqlite"_s));
        m_store->migrate();
        const double y2019 = 1'546'300'800; // 2019-01-01 UTC
        m_now = double(QDateTime::currentSecsSinceEpoch());
        auto archived = item(6, y2019, u"/Photos/hidden.jpg"_s, u"Lisbon"_s);
        archived.isArchived = true;
        auto live = item(7, m_now - 3600, u"/Photos/Cam/live.heic"_s);
        live.livePhotoPeer = 8;
        auto motion = item(8, m_now - 3600, u"/Photos/Cam/live.mov"_s, {}, false, MediaKind::Video);
        motion.isLivePhotoVideo = true;
        m_store->upsert({item(1, y2019 + 1000, u"/Photos/Camera/beach.jpg"_s, u"Lisbon"_s),
                         item(2, y2019 + 2000, u"/Photos/Camera/clip.mp4"_s, u"Lisbon"_s, true, MediaKind::Video),
                         item(3, y2019 + 3000, u"/Photos/Cam/tram.jpg"_s, u"Porto"_s),
                         item(4, m_now - 86400 * 2, u"/Photos/Screenshots/Screenshot 2026-11-01.png"_s),
                         item(5, m_now - 86400 * 40, u"/Other/100%_done.jpg"_s, {}, true), archived, live, motion});
        auto &db = m_store->db();
        db.run(u"INSERT INTO person(name, itemCount) VALUES ('Anna', 2)"_s);
        db.run(u"INSERT INTO personItem(person, detectionId, fileId, childName) VALUES ('Anna', 1, 1, 'a'), ('Anna', 2, 3, 'b')"_s);
        db.run(u"INSERT INTO tag(id, name) VALUES (10, 'Beach')"_s);
        db.run(u"INSERT INTO tagItem(tagId, fileId) VALUES (10, 1), (10, 5)"_s);
        db.run(u"INSERT INTO album(id, kind, name, title) VALUES ('own:Trip', 'own', 'Trip', 'Trip')"_s);
        db.run(u"INSERT INTO albumItem(albumId, fileId, childName) VALUES ('own:Trip', 2, 'x'), ('own:Trip', 3, 'y')"_s);
    }

    void evaluatesConditions()
    {
        auto &db = m_store->db();
        auto rule = [](QList<SmartCondition> conditions, SmartRule::Match match = SmartRule::Match::All) {
            SmartRule r;
            r.match = match;
            r.conditions = conditions;
            return r;
        };
        using T = SmartCondition::Type;
        auto run = [&](const SmartRule &r) { return ids(Organize::ruleItems(db, r)); };
        QCOMPARE(run(rule({text(T::Place, u"lisbon"_s)})), (QList<FileId>{2, 1}));
        QCOMPARE(run(rule({text(T::Person, u"Anna"_s)})), (QList<FileId>{3, 1}));
        QCOMPARE(run(rule({text(T::Tag, u"beach"_s)})), (QList<FileId>{5, 1}));
        QCOMPARE(run(rule({text(T::Album, u"Trip"_s)})), (QList<FileId>{3, 2}));
        QCOMPARE(run(rule({SmartCondition{T::Favorite}})), (QList<FileId>{5, 2}));
        QCOMPARE(run(rule({text(T::MediaType, u"video"_s)})), QList<FileId>{2});
        QCOMPARE(run(rule({text(T::MediaType, u"livePhoto"_s)})), QList<FileId>{7});
        QCOMPARE(run(rule({text(T::MediaType, u"screenshot"_s)})), QList<FileId>{4});
        // Folders and below; /Photos/Cam is not /Photos/Camera.
        QCOMPARE(run(rule({text(T::Folder, u"/Photos/Cam"_s)})), (QList<FileId>{7, 3}));
        QCOMPARE(run(rule({text(T::Folder, u"/Photos/Camera/"_s)})), (QList<FileId>{2, 1}));
        // LIKE wildcards are taken literally.
        QCOMPARE(run(rule({text(T::Name, u"100%"_s)})), QList<FileId>{5});
        QCOMPARE(run(rule({text(T::Name, u"%"_s)})), QList<FileId>{5});
        QCOMPARE(run(rule({text(T::Text, u"porto"_s)})), QList<FileId>{3});
        SmartCondition recent{T::WithinLastDays};
        recent.days = 7;
        QCOMPARE(run(rule({recent})), (QList<FileId>{7, 4}));
        SmartCondition old{T::OlderThanDays};
        old.days = 30;
        QCOMPARE(run(rule({old})), (QList<FileId>{5, 3, 2, 1}));
        SmartCondition range{T::DateRange};
        range.start = 1'546'300'800;
        range.end = range.start + 2500;
        QCOMPARE(run(rule({range})), (QList<FileId>{2, 1}));
        // Negation, Any, None, groups.
        QCOMPARE(run(rule({text(T::Place, u"Lisbon"_s), text(T::MediaType, u"video"_s, true)})), QList<FileId>{1});
        QCOMPARE(run(rule({text(T::Place, u"Porto"_s), SmartCondition{T::Favorite}}, SmartRule::Match::Any)), (QList<FileId>{5, 3, 2}));
        QCOMPARE(run(rule({text(T::Place, u"Lisbon"_s), SmartCondition{T::Favorite}}, SmartRule::Match::None)), (QList<FileId>{7, 4, 3}));
        SmartCondition group{T::Group};
        group.children = {text(T::Place, u"Porto"_s), text(T::Tag, u"Beach"_s)};
        QCOMPARE(run(rule({text(T::Person, u"Anna"_s), group})), (QList<FileId>{3, 1}));
        // Unknown conditions match nothing; the archive and Live Photo videos never show up.
        SmartCondition unknown{T::Unsupported};
        QVERIFY(run(rule({unknown})).isEmpty());
        QVERIFY(!run(rule({text(T::Place, u"Lisbon"_s)})).contains(6));
        // Order and limit; the count.
        auto r = rule({text(T::Place, u"Lisbon"_s)});
        r.newestFirst = false;
        QCOMPARE(run(r), (QList<FileId>{1, 2}));
        r.limit = 1;
        QCOMPARE(run(r), QList<FileId>{1});
        QList<FileId> first;
        QCOMPARE(Organize::ruleCount(db, rule({text(T::Folder, u"/Photos"_s)}), &first, 2), 5);
        QCOMPARE(first, (QList<FileId>{7, 4}));
        // An empty rule matches nothing (the builder does not save it).
        QVERIFY(run(rule({text(T::Place, u""_s)})).isEmpty());
        QVERIFY(!Organize::hasCameraDetails(db));
    }

    void smartAlbumsWithRules()
    {
        auto &db = m_store->db();
        SmartRule rule;
        rule.conditions = {text(SmartCondition::Type::Person, u"Anna"_s)};
        const QString id = Organize::addRuleSmartAlbum(db, u"Anna"_s, rule);
        const auto album = Discover::smartAlbum(db, id);
        QVERIFY(album);
        QVERIFY(!album->rules.isEmpty());
        // The grid's query source takes the rule JSON as its key.
        MediaFilter filter;
        filter.source = MediaFilter::Source::Query;
        filter.key = album->rules;
        QCOMPARE(ids(m_store->gridItems(filter)), (QList<FileId>{3, 1}));
        QVERIFY(AccountStore::tablesFor(filter).contains(u"tag"_s));
        // Saved searches open in the builder as rules; saving turns them into rule albums.
        const QString search = Discover::addSmartAlbum(db, u"Lisbon"_s, {SearchFilter::place(u"Lisbon"_s), SearchFilter::favorites()});
        auto loaded = Organize::smartAlbumRule(db, search);
        QVERIFY(loaded);
        QCOMPARE(loaded->first, u"Lisbon"_s);
        QCOMPARE(loaded->second.conditions.size(), 2);
        QCOMPARE(ids(Organize::ruleItems(db, loaded->second)), QList<FileId>{2});
        loaded->second.match = SmartRule::Match::Any;
        Organize::updateSmartAlbumRule(db, search, u"Lisbon or favourites"_s, loaded->second);
        const auto updated = Discover::smartAlbum(db, search);
        QCOMPARE(updated->name, u"Lisbon or favourites"_s);
        QCOMPARE(ids(Discover::searchItems(db, updated->rules)), (QList<FileId>{5, 2, 1}));
        QVERIFY(!Organize::smartAlbumRule(db, u"nope"_s));
    }

    void folderRulesAndLog()
    {
        auto &db = m_store->db();
        domain::FolderRule rule;
        rule.id = u"r1"_s;
        rule.name = u"Inbox"_s;
        rule.folder = u"/Photos/Cam"_s;
        Organize::saveFolderRule(db, rule);
        rule.album = u"Trip"_s;
        Organize::saveFolderRule(db, rule);
        domain::FolderRule second = rule;
        second.id = u"r2"_s;
        Organize::saveFolderRule(db, second);
        const auto rules = Organize::folderRules(db);
        QCOMPARE(rules.size(), size_t(2));
        QCOMPARE(rules[0].album, u"Trip"_s);
        QCOMPARE(rules[1].id, u"r2"_s);

        Organize::markHandled(db, u"r1"_s, {3, 7, 3});
        QCOMPARE(Organize::handledFiles(db).value(u"r1"_s), (QSet<FileId>{3, 7}));
        Organize::removeFolderRule(db, u"r1"_s);
        QVERIFY(Organize::handledFiles(db).isEmpty());
        QCOMPARE(Organize::folderRules(db).size(), size_t(1));

        for (int i = 0; i < Organize::maxLogEntries + 5; ++i)
            Organize::addLog(db, {0, u"r2"_s, u"Inbox"_s, double(i), i, u"Mac"_s, {}});
        const auto entries = Organize::log(db, 1000);
        QCOMPARE(int(entries.size()), Organize::maxLogEntries);
        QCOMPARE(entries.front().count, Organize::maxLogEntries + 4);

        const auto photos = Organize::folderRulePhotos(db, {u"/Photos/Cam/"_s});
        QCOMPARE(photos.size(), 3);
        QCOMPARE(photos[0].fileId, 3);
        QVERIFY(photos[2].isLivePhotoVideo || photos[1].isLivePhotoVideo);
        QCOMPARE(Organize::albumMembers(db).value(u"trip"_s), (QSet<FileId>{2, 3}));
    }

    void importJournal()
    {
        auto &db = m_store->db();
        QVERIFY(!Organize::unfinishedImportRun(db));
        Organize::saveImportRun(db, {u"k1"_s, {u"/tmp/Takeout"_s, u"/tmp/a.zip"_s}, u"/Photos/Google Photos"_s, 10, 0, {}});
        Organize::setImportItem(db, u"k1"_s, u"i1"_s, {u"uploaded"_s, u"/Photos/x.jpg"_s, 42, {}});
        Organize::setImportItem(db, u"k1"_s, u"i2"_s, {u"matched"_s, u"/Photos/y.jpg"_s, 43, u"backupRules"_s});
        Organize::setImportItem(db, u"k1"_s, u"i2"_s, {u"matched"_s, u"/Photos/y.jpg"_s, 43, u"nameAndSize"_s});
        const auto run = Organize::unfinishedImportRun(db);
        QVERIFY(run);
        QCOMPARE(run->sources.size(), 2);
        const auto items = Organize::importItems(db, u"k1"_s);
        QCOMPARE(items.size(), 2);
        QCOMPARE(items.value(u"i1"_s).fileId, 42);
        QCOMPARE(items.value(u"i2"_s).detail, u"nameAndSize"_s);
        Organize::finishImportRun(db, u"k1"_s, u"{}"_s);
        QVERIFY(!Organize::unfinishedImportRun(db));
        QVERIFY(Organize::importRun(db, u"k1"_s)->finishedAt > 0);
        // Running the same files again starts a new pass.
        Organize::saveImportRun(db, {u"k1"_s, {u"/tmp/Takeout"_s}, u"/Photos"_s, 0, 0, {}});
        QVERIFY(Organize::unfinishedImportRun(db));
        Organize::removeImportRun(db, u"k1"_s);
        QVERIFY(Organize::importItems(db, u"k1"_s).isEmpty());
    }

private:
    std::unique_ptr<QTemporaryDir> m_dir;
    std::unique_ptr<AccountStore> m_store;
    double m_now = 0;
};

QTEST_GUILESS_MAIN(TestOrganizeStore)
#include "test_organize_store.moc"
