// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// create-finish: smart album rules with camera and lens conditions over Insights' EXIF facts (migration 10), and the
// smart album rows the shared list syncs (SPEC §16.4).

#include "store/AccountStore.h"
#include "store/CullStore.h"
#include "store/OrganizeStore.h"
#include "store/SearchStore.h"
#include "store/SmartAlbumStore.h"

#include <QJsonArray>
#include <QTemporaryDir>
#include <QTest>

using namespace ncp;
using namespace ncp::store;
using ncp::domain::ExifFacts;
using ncp::domain::SmartCondition;
using ncp::domain::SmartRule;
using namespace Qt::StringLiterals;

namespace {

MediaItem item(FileId id, double time)
{
    MediaItem m;
    m.fileId = id;
    m.path = u"/Photos/"_s + QString::number(id) + u".jpg"_s;
    m.name = QString::number(id) + u".jpg"_s;
    m.mimeType = u"image/jpeg"_s;
    m.kind = MediaKind::Image;
    m.etag = u"e"_s + QString::number(id);
    m.capturedAt = time;
    m.modifiedAt = time;
    m.uploadedAt = time;
    return m;
}

SmartRule rule(SmartCondition::Type type, const QString &value, bool negated = false)
{
    SmartCondition c{type, value};
    c.negated = negated;
    SmartRule r;
    r.conditions = {c};
    return r;
}

QList<FileId> ids(const std::vector<GridItem> &items)
{
    QList<FileId> result;
    for (const auto &i : items)
        result.append(i.fileId);
    return result;
}

} // namespace

class TestCreateStore : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void init()
    {
        m_dir = std::make_unique<QTemporaryDir>();
        m_store = std::make_unique<AccountStore>(m_dir->filePath(u"library.sqlite"_s));
        m_store->migrate();
        m_store->upsert({item(1, 1000), item(2, 2000), item(3, 3000), item(4, 4000)});
        CullStore cull(*m_store);
        auto facts = [](const QString &make, const QString &model, const QString &lens) {
            QHash<QString, QString> tags{{u"Make"_s, make}, {u"Model"_s, model}};
            if (!lens.isEmpty())
                tags.insert(u"LensModel"_s, lens);
            return ExifFacts::parse(tags);
        };
        cull.saveExif(1, u"e1"_s, facts(u"NIKON CORPORATION"_s, u"NIKON D750"_s, u"AF-S NIKKOR 85mm f/1.8G"_s));
        cull.saveExif(2, u"e2"_s, facts(u"Apple"_s, u"iPhone 12 Pro"_s, u"iPhone 12 Pro back triple camera 4.2mm f/1.6"_s));
        cull.saveExif(3, u"e3"_s, facts(u"Canon"_s, u"Canon EOS R10"_s, {}));
        // 4: no EXIF read yet.
    }

    void migratesToCameraColumns()
    {
        QCOMPARE(m_store->db().userVersion(), AccountStore::schemaVersion);
        QVERIFY(AccountStore::schemaVersion >= 10);
        QCOMPARE(m_store->db().scalar(u"SELECT make FROM insightsExif WHERE fileId = 1"_s).value_or(QVariant()).toString(),
                 u"NIKON CORPORATION"_s);
        QCOMPARE(m_store->db().scalar(u"SELECT model FROM insightsExif WHERE fileId = 2"_s).value_or(QVariant()).toString(),
                 u"iPhone 12 Pro"_s);
        QCOMPARE(m_store->db().scalar(u"SELECT camera FROM insightsExif WHERE fileId = 1"_s).value_or(QVariant()).toString(),
                 u"Nikon D750"_s);
    }

    void matchesCameraAndLens()
    {
        auto &db = m_store->db();
        using T = SmartCondition::Type;
        auto run = [&](const SmartRule &r) { return ids(Organize::ruleItems(db, r)); };
        // Make, model or the camera's name, case-insensitive (Apple: "Camera make or model contains the text").
        QCOMPARE(run(rule(T::Camera, u"nikon"_s)), (QList<FileId>{1}));
        QCOMPARE(run(rule(T::Camera, u"Corporation"_s)), (QList<FileId>{1}));
        QCOMPARE(run(rule(T::Camera, u"Apple"_s)), (QList<FileId>{2})); // the name is "iPhone 12 Pro"; the make matches
        QCOMPARE(run(rule(T::Camera, u"EOS"_s)), (QList<FileId>{3}));
        QCOMPARE(run(rule(T::Camera, u"Leica"_s)), QList<FileId>{});
        QCOMPARE(run(rule(T::Lens, u"85mm"_s)), (QList<FileId>{1}));
        QCOMPARE(run(rule(T::Lens, u"f/1.6"_s)), (QList<FileId>{2}));
        // "is not": photos without the details count as not matching.
        QCOMPARE(run(rule(T::Camera, u"Nikon"_s, true)), (QList<FileId>{4, 3, 2}));
        // `%` and `_` are taken literally.
        QCOMPARE(run(rule(T::Lens, u"%"_s)), QList<FileId>{});
        QVERIFY(Organize::ruleTables().contains(u"insightsExif"_s));
        QVERIFY(Organize::hasCameraDetails(db));
        QCOMPARE(Organize::cameraNames(db, false).size(), 3);
        QVERIFY(Organize::cameraNames(db, true).contains(u"AF-S NIKKOR 85mm f/1.8G"_s));
        QCOMPARE(Organize::ruleCount(db, rule(T::Camera, u"o"_s), nullptr, 0), 3); // Nikon, iPhone and Canon
    }

    void smartAlbumRowsAndChanges()
    {
        auto &db = m_store->db();
        // A saved search (chips) and a rule album.
        const QString search = Discover::addSmartAlbum(db, u"Lisbon"_s, {domain::SearchFilter::place(u"Lisbon"_s)});
        const QString built = Organize::addRuleSmartAlbum(db, u"Nikon"_s, rule(SmartCondition::Type::Camera, u"Nikon"_s));
        const auto rows = SmartAlbums::rows(db);
        QCOMPARE(rows.size(), size_t(2));
        for (const auto &r : rows) {
            const SmartRule parsed = SmartRule::fromJsonString(r.rule);
            if (r.id == search) {
                QCOMPARE(parsed.conditions.first().type, SmartCondition::Type::Place);
            } else {
                QCOMPARE(r.id, built);
                QCOMPARE(parsed.conditions.first().type, SmartCondition::Type::Camera);
            }
        }
        // A merge renames one, adds one and deletes the other.
        domain::SmartAlbumSyncing::Changes changes;
        domain::SmartAlbumRecord renamed;
        renamed.id = built;
        renamed.name = u"My Nikon"_s;
        renamed.setSmartRule(rule(SmartCondition::Type::Camera, u"Nikon"_s));
        domain::SmartAlbumRecord added;
        added.id = u"from-mac"_s;
        added.name = u"85 mm"_s;
        added.setSmartRule(rule(SmartCondition::Type::Lens, u"85mm"_s));
        changes.upserts = {renamed, added};
        changes.removals = {search};
        SmartAlbums::apply(db, changes);
        const auto after = SmartAlbums::rows(db);
        QCOMPARE(after.size(), size_t(2));
        const auto fromMac = Organize::smartAlbumRule(db, u"from-mac"_s);
        QVERIFY(fromMac);
        QCOMPARE(fromMac->first, u"85 mm"_s);
        QCOMPARE(ids(Organize::ruleItems(db, fromMac->second)), (QList<FileId>{1}));
        QCOMPARE(Organize::smartAlbumRule(db, built)->first, u"My Nikon"_s);
        QVERIFY(!Organize::smartAlbumRule(db, search));
        // The rows now match the records: nothing more to change.
        domain::SmartAlbumList list;
        list.records = {renamed, added};
        QVERIFY(domain::SmartAlbumSyncing::changes(list, after).isEmpty());
    }

private:
    std::unique_ptr<QTemporaryDir> m_dir;
    std::unique_ptr<AccountStore> m_store;
};

QTEST_GUILESS_MAIN(TestCreateStore)
#include "test_create_store.moc"
