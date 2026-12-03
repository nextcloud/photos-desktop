// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// create-finish: person sticker packs, collage print pages and PDFs, the then-and-now time-lapse frames, and smart
// albums shared through the user's files (Apple §15.8.2, §15.8.3, §15.6, §16.4).

#include "domain/CollagePrint.h"
#include "domain/SmartAlbumList.h"
#include "domain/StickerSubjects.h"
#include "media/CollagePdf.h"
#include "media/ThenNowVideo.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTest>

using namespace ncp;
using namespace ncp::domain;
using namespace Qt::StringLiterals;

namespace {

MediaItem photo(qint64 id, double time, bool favorite = false)
{
    MediaItem item;
    item.fileId = id;
    item.kind = MediaKind::Image;
    item.mimeType = u"image/jpeg"_s;
    item.capturedAt = time;
    item.modifiedAt = time;
    item.isFavorite = favorite;
    return item;
}

bool contains(const QList<QPointF> &polygon, const QPointF &point)
{
    // Even-odd rule.
    bool inside = false;
    for (qsizetype i = 0, j = polygon.size() - 1; i < polygon.size(); j = i++) {
        const QPointF &a = polygon[i];
        const QPointF &b = polygon[j];
        if ((a.y() > point.y()) != (b.y() > point.y()) && point.x() < (b.x() - a.x()) * (point.y() - a.y()) / (b.y() - a.y()) + a.x())
            inside = !inside;
    }
    return inside;
}

SmartAlbumRecord record(const QString &id, const QString &name, double modifiedAt, bool deleted = false)
{
    SmartAlbumRecord r;
    r.id = id;
    r.name = name;
    r.rule = QJsonObject{{u"all"_s, QJsonArray{QJsonObject{{u"type"_s, u"place"_s}, {u"value"_s, name}}}}};
    r.modifiedAt = modifiedAt;
    r.deleted = deleted;
    return r;
}

SmartAlbumRow row(const QString &id, const QString &name, const QString &place)
{
    SmartRule rule;
    SmartCondition c{SmartCondition::Type::Place, place};
    rule.conditions = {c};
    return {id, name, rule.toJsonString()};
}

} // namespace

class TestCreate : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    // MARK: Sticker packs

    void packChoosesLargeFacesFavouritesFirst()
    {
        std::vector<MediaItem> items;
        QHash<qint64, QRectF> faces;
        for (int i = 1; i <= 20; ++i) {
            items.push_back(photo(i, 1'600'000'000.0 + i * 86'400, i % 5 == 0));
            // Every third face is too small (a crowd), the others grow with the id.
            faces.insert(i, QRectF(0.3, 0.2, i % 3 == 0 ? 0.04 : 0.06 + i * 0.005, 0.1));
        }
        auto video = photo(99, 1'600'000'000);
        video.kind = MediaKind::Video;
        items.push_back(video);
        faces.insert(99, QRectF(0.1, 0.1, 0.5, 0.5));
        const auto chosen = StickerSubjects::packPhotos(items, faces);
        QCOMPARE(chosen.size(), qsizetype(StickerSubjects::packSize));
        for (const auto id : chosen) {
            QVERIFY(id != 99);
            QVERIFY(id % 3 != 0);
        }
        // Favourites (5, 10, 20; 15 has a small face) come in, at most half of the pack.
        int favourites = 0;
        for (const auto id : chosen)
            favourites += id % 5 == 0 ? 1 : 0;
        QCOMPARE(favourites, 3);
        // Larger faces first.
        for (qsizetype i = 1; i < chosen.size(); ++i)
            QVERIFY(faces.value(chosen[i - 1]).width() >= faces.value(chosen[i]).width());
        QVERIFY(StickerSubjects::packPhotos(items, {}).isEmpty());
        QCOMPARE(StickerSubjects::packPhotos(items, faces, 3).size(), 3);
    }

    void portraitOutlineHoldsHeadAndShoulders()
    {
        const QRectF face(0.4, 0.2, 0.2, 0.15);
        const auto outline = StickerSubjects::portraitOutline(face, 4.0 / 3);
        QVERIFY(outline.size() > 20);
        QVERIFY(contains(outline, face.center()));
        // Room for the hair above the face, the shoulders below it, nothing far beside it.
        QVERIFY(contains(outline, QPointF(face.center().x(), face.top() - 0.02)));
        QVERIFY(contains(outline, QPointF(face.center().x() - face.width(), face.bottom() + face.height() * 1.2)));
        QVERIFY(!contains(outline, QPointF(0.05, 0.25)));
        for (const auto &p : outline) {
            QVERIFY(p.x() >= 0 && p.x() <= 1);
            QVERIFY(p.y() >= 0 && p.y() <= 1);
        }
        // A face at the edge stays inside the picture.
        for (const auto &p : StickerSubjects::portraitOutline(QRectF(0.85, 0.6, 0.2, 0.3), 0.75)) {
            QVERIFY(p.x() >= 0 && p.x() <= 1);
            QVERIFY(p.y() >= 0 && p.y() <= 1);
        }
        QVERIFY(StickerSubjects::portraitOutline(QRectF(), 1).isEmpty());
    }

    // MARK: Collage print pages and PDF

    void printPages()
    {
        QCOMPARE(CollagePrint::pageSize(u"square"_s), QSizeF(576, 576));
        QCOMPARE(CollagePrint::pageSize(u"portrait"_s), QSizeF(576, 720));
        QCOMPARE(CollagePrint::pageSize(u"landscape"_s), QSizeF(648, 432));
        QCOMPARE(CollagePrint::pageSize(u"story"_s), QSizeF(324, 576));
        QCOMPARE(CollagePrint::pageSize(u"unknown"_s), QSizeF(576, 576));
        QVERIFY(CollagePrint::pageLabel(u"portrait"_s).startsWith(u"8 × 10"_s));
        QVERIFY(CollagePrint::pageLabel(u"story"_s).contains(u"4"_s));
        // The canvas has the page's shape: it fills the page.
        QCOMPARE(CollagePrint::placement(QSizeF(1000, 1250), QRectF(0, 0, 2400, 3000)), QRectF(0, 0, 2400, 3000));
        // On other paper: as large as fits, centred.
        QCOMPARE(CollagePrint::placement(QSizeF(1000, 1000), QRectF(0, 0, 2550, 3300)), QRectF(0, 375, 2550, 2550));
        QCOMPARE(CollagePrint::placement(QSizeF(1500, 1000), QRectF(10, 10, 1000, 1000)), QRectF(10, 10 + 500.0 / 3, 1000, 2000.0 / 3));
    }

    void writesPrintSizePdf()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(u"card.pdf"_s);
        QRectF drawn;
        QVERIFY(media::CollagePdf::write(path, CollagePrint::pageSize(u"portrait"_s), u"Lisbon 2025"_s, [&](QPainter &painter, const QRectF &page) {
            drawn = page;
            painter.fillRect(page, Qt::red);
            painter.drawText(page, Qt::AlignCenter, u"Lisbon"_s);
        }));
        // 8 × 10 in at 300 dpi.
        QCOMPARE(drawn, QRectF(0, 0, 2400, 3000));
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray pdf = file.readAll();
        QVERIFY(pdf.startsWith("%PDF-"));
        static const QRegularExpression mediaBox(u"/MediaBox \\[\\s*0 0 ([\\d.]+) ([\\d.]+)\\s*\\]"_s);
        const auto match = mediaBox.match(QString::fromLatin1(pdf));
        QVERIFY(match.hasMatch());
        QCOMPARE(qRound(match.captured(1).toDouble()), 576);
        QCOMPARE(qRound(match.captured(2).toDouble()), 720);
        QCOMPARE(pdf.count("/Type /Page\n") + pdf.count("/Type /Page "), 1);
        QVERIFY(!media::CollagePdf::write(dir.filePath(u"none.pdf"_s), QSizeF(), {}, [](QPainter &, const QRectF &) {}));
    }

    // MARK: Then and now as a video

    void timeLapseFrames()
    {
        QImage red(400, 300, QImage::Format_RGB32);
        red.fill(Qt::red);
        QImage blue(300, 400, QImage::Format_RGB32);
        blue.fill(Qt::blue);
        QImage green(400, 300, QImage::Format_RGB32);
        green.fill(Qt::green);
        // Most landscape: a landscape video; most portrait: a portrait one.
        QCOMPARE(media::ThenNowVideo::size({red, blue, green}), QSize(1920, 1080));
        QCOMPARE(media::ThenNowVideo::size({blue, blue, red}, 720), QSize(720, 1280));
        QCOMPARE(media::ThenNowVideo::filled(QSizeF(400, 300), QRectF(0, 0, 160, 90), 1), QRectF(0, -15, 160, 120));
        QCOMPARE(media::ThenNowVideo::filled(QSizeF(400, 300), QRectF(0, 0, 160, 90), 2), QRectF(-80, -75, 320, 240));

        const auto plan = media::ThenNowVideo::plan(3);
        QVERIFY(!plan.loops);
        QCOMPARE(plan.duration(), 2 * (1.6 + 0.9) + 1.6);
        const media::ThenNowVideo video({{red, u"2014"_s}, {blue, u"2019"_s}, {green, u"2025"_s}}, QSize(320, 180), plan);
        QCOMPARE(video.duration(), plan.duration());
        const QPoint middle(160, 60);
        // Held: the first year.
        QCOMPARE(QColor(video.render(0.5).pixel(middle)).red(), 255);
        // Half-way through the cross-fade into the second.
        const QColor mixed(video.render(1.6 + 0.45).pixel(middle));
        QVERIFY(mixed.red() > 100 && mixed.red() < 160);
        QVERIFY(mixed.blue() > 100 && mixed.blue() < 160);
        // The last year stays at the end, also after it.
        QCOMPARE(QColor(video.render(video.duration()).pixel(middle)).green(), 255);
        QCOMPARE(QColor(video.render(video.duration() + 5).pixel(middle)).green(), 255);
        // The year is burnt in, white, in the lower left corner.
        const QImage frame = video.render(0.5);
        int white = 0;
        for (int y = 120; y < 175; ++y) {
            for (int x = 5; x < 120; ++x) {
                const QColor c(frame.pixel(x, y));
                white += c.red() > 240 && c.green() > 240 && c.blue() > 240 ? 1 : 0;
            }
        }
        QVERIFY(white > 30);
        QCOMPARE(QColor(frame.pixel(300, 10)).red(), 255); // no caption up there
        // No pictures: black frames.
        const media::ThenNowVideo empty({}, QSize(64, 36), media::ThenNowVideo::plan(0));
        QCOMPARE(QColor(empty.render(0).pixel(10, 10)), QColor(Qt::black));
    }

    // MARK: Smart albums shared through the user's files

    void readsAndWritesTheAppleFile()
    {
        QFile file(QFINDTESTDATA(u"fixtures/smart-albums-apple.json"_s));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto list = SmartAlbumList::decode(file.readAll());
        QVERIFY(list);
        QCOMPARE(list->version, 1);
        QCOMPARE(list->records.size(), size_t(3)); // the record without an id is skipped
        QCOMPARE(list->live().size(), size_t(2));
        const auto &portraits = list->records[0];
        QCOMPARE(portraits.name, u"Sharp portraits"_s);
        QVERIFY(!portraits.newestFirst);
        QCOMPARE(portraits.limit, 50);
        QCOMPARE(portraits.modifiedAt, 1764000000.25);
        // This app reads the rule: person and lens it knows, rating, focal length and flag it keeps as written.
        const SmartRule rule = portraits.smartRule();
        QCOMPARE(rule.conditions.size(), 4);
        QCOMPARE(rule.conditions[0].type, SmartCondition::Type::Person);
        QCOMPARE(rule.conditions[1].type, SmartCondition::Type::Unsupported);
        QCOMPARE(rule.conditions[2].type, SmartCondition::Type::Group);
        QCOMPARE(rule.conditions[2].children[0].type, SmartCondition::Type::Lens);
        QCOMPARE(rule.conditions[2].children[0].value, u"85mm"_s);
        QVERIFY(rule.needsCamera());
        QVERIFY(rule.conditions[3].negated);
        QVERIFY(!rule.newestFirst);
        QCOMPARE(rule.limit, 50);
        // Written back unchanged: the rule as it came and the key this version does not know ("tint").
        const auto again = SmartAlbumList::decode(list->encode());
        QVERIFY(again);
        QCOMPARE(*again, *list);
        const QJsonObject written = QJsonDocument::fromJson(list->encode()).object().value(u"items").toArray().at(0).toObject();
        QCOMPARE(written.value(u"tint").toString(), u"blue"_s);
        QCOMPARE(written.value(u"rule").toObject(), portraits.rule);
        QCOMPARE(written.value(u"sort").toString(), u"oldestFirst"_s);
        QVERIFY(!written.contains(u"deleted"));
        // The rule this app makes of it gives the same rule again (nothing lost on the way through the table).
        QCOMPARE(SmartRule::fromJsonString(rule.toJsonString()), rule);
        QVERIFY(!SmartAlbumList::decode("not json"));
        QVERIFY(!SmartAlbumList::decode("[1, 2]"));
    }

    void lensConditionRoundTrip()
    {
        SmartCondition lens{SmartCondition::Type::Lens, u"EF 50mm"_s};
        QCOMPARE(lens.toJson(), (QJsonObject{{u"type"_s, u"lens"_s}, {u"value"_s, u"EF 50mm"_s}}));
        QCOMPARE(SmartCondition::fromJson(lens.toJson()), lens);
        QVERIFY(lens.needsCamera());
        QVERIFY(!lens.label().isEmpty());
        QVERIFY(SmartCondition{SmartCondition::Type::Lens}.isIncomplete());
    }

    void mergesRecordByRecord()
    {
        const double now = 1'764'000'000;
        SmartAlbumList mine;
        mine.records = {record(u"a"_s, u"Lisbon"_s, now - 50), record(u"b"_s, u"Porto"_s, now - 10), record(u"c"_s, u"Rome"_s, now - 5)};
        SmartAlbumList theirs;
        theirs.records = {record(u"b"_s, u"Porto (theirs)"_s, now - 20), record(u"a"_s, u"Lisbon (theirs)"_s, now - 40),
                          record(u"c"_s, u"Rome"_s, now - 5, true), record(u"d"_s, u"Oslo"_s, now - 30)};
        const auto merged = mine.merged(theirs, now);
        QCOMPARE(merged.records.size(), size_t(4));
        // Order: this list's, then the other's new ones.
        QCOMPARE(merged.records[0].id, u"a"_s);
        QCOMPARE(merged.records[3].id, u"d"_s);
        // The newer change wins; on the same time the deletion wins.
        QCOMPARE(merged.records[0].name, u"Lisbon (theirs)"_s);
        QCOMPARE(merged.records[1].name, u"Porto"_s);
        QVERIFY(merged.records[2].deleted);
        // Commutative: the other way round gives the same records.
        const auto reverse = theirs.merged(mine, now);
        for (const auto &r : merged.records)
            QCOMPARE(*reverse.find(r.id), r);
        // Same time, same deletion state: the same winner on every device.
        const auto x = record(u"e"_s, u"Alpha"_s, now);
        const auto y = record(u"e"_s, u"Beta"_s, now);
        QCOMPARE(SmartAlbumList::winner(x, y).name, SmartAlbumList::winner(y, x).name);
        // Old tombstones go.
        SmartAlbumList old;
        old.records = {record(u"f"_s, u"Old"_s, now - SmartAlbumList::tombstoneLifetime - 1, true)};
        QVERIFY(old.merged(SmartAlbumList(), now).records.empty());
        // Stamps always move forward, even with a clock behind.
        QCOMPARE(SmartAlbumList::stamp(now + 100, now), now + 100.001);
        QCOMPARE(SmartAlbumList::stamp(now - 100, now), now);
        QCOMPARE(SmartAlbumList::stamp(std::nullopt, now), now);
    }

    void reconcilesTheDevicesAlbums()
    {
        const double then = 1'764'000'000;
        const double now = then + 600;
        SmartAlbumList known;
        auto apple = record(u"a"_s, u"Lisbon"_s, then);
        apple.extra.insert(u"tint"_s, u"blue"_s);
        known.records = {apple, record(u"b"_s, u"Porto"_s, then), record(u"c"_s, u"Rome"_s, then)};
        // "a" unchanged, "b" renamed here, "c" deleted here, "n" new here.
        const std::vector<SmartAlbumRow> rows{row(u"a"_s, u"Lisbon"_s, u"Lisbon"_s), row(u"b"_s, u"Porto 2025"_s, u"Porto"_s),
                                              row(u"n"_s, u"Oslo"_s, u"Oslo"_s)};
        const auto list = SmartAlbumSyncing::reconcile(known, rows, now);
        QCOMPARE(list.records.size(), size_t(4));
        QCOMPARE(*list.find(u"a"_s), apple); // untouched: written back as read
        QCOMPARE(list.find(u"b"_s)->name, u"Porto 2025"_s);
        QCOMPARE(list.find(u"b"_s)->modifiedAt, now);
        QVERIFY(list.find(u"c"_s)->deleted);
        QCOMPARE(list.find(u"c"_s)->modifiedAt, now);
        QCOMPARE(list.find(u"n"_s)->modifiedAt, now);
        QCOMPARE(list.find(u"n"_s)->smartRule().conditions.first().value, u"Oslo"_s);
        // Nothing changed: the same list.
        QCOMPARE(SmartAlbumSyncing::reconcile(list, {row(u"a"_s, u"Lisbon"_s, u"Lisbon"_s), row(u"b"_s, u"Porto 2025"_s, u"Porto"_s),
                                                     row(u"n"_s, u"Oslo"_s, u"Oslo"_s)}, now + 60),
                 list);

        // After a merge: what the device has to change.
        SmartAlbumList merged = list;
        merged.upsert(record(u"n"_s, u"Oslo (renamed on the Mac)"_s, 0), now + 5);
        merged.upsert(record(u"m"_s, u"From the Mac"_s, 0), now + 5);
        merged.remove(u"a"_s, now + 5);
        const auto changes = SmartAlbumSyncing::changes(merged, rows);
        QCOMPARE(changes.removals, QStringList{u"a"_s});
        QStringList upserted;
        for (const auto &r : changes.upserts)
            upserted.append(r.id);
        upserted.sort();
        // "b" is in the table as the list says; "c" is a tombstone without a row.
        QCOMPARE(upserted, (QStringList{u"m"_s, u"n"_s}));
    }
};

QTEST_MAIN(TestCreate)
#include "test_create.moc"
