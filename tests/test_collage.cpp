// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Collage layouts and photo choice, sticker subjects and packs, postcard rules (Apple §15.8.2, §15.8.3, §16.7.1).
// Cases ported from photos-apple: PhotosDomainTests/ExtrasTests.swift (CollageLayoutTests, CollagePickerTests,
// StickerSubjectsTests) and FamilyTests.swift (PostcardTests).

#include "domain/CollageLayout.h"
#include "domain/PostcardRules.h"
#include "domain/StickerSubjects.h"

#include <QMap>
#include <QSet>
#include <QTest>

#include <cmath>

using namespace ncp;
using namespace ncp::domain;
using namespace Qt::StringLiterals;

namespace {

double day(int year, int month, int d, int hour = 12)
{
    return double(QDateTime(QDate(year, month, d), QTime(hour, 0), QTimeZone::UTC).toSecsSinceEpoch());
}

std::vector<CollagePhoto> photos(const QList<double> &aspects)
{
    std::vector<CollagePhoto> result;
    for (int i = 0; i < aspects.size(); ++i)
        result.push_back(CollagePhoto::make(i + 1, aspects[i]));
    return result;
}

MediaItem media(qint64 id, double timestamp, bool favorite = false, MediaKind kind = MediaKind::Image, const QString &name = {})
{
    MediaItem item;
    item.fileId = id;
    item.name = name.isEmpty() ? u"p%1.jpg"_s.arg(id) : name;
    item.path = u"/Photos/"_s + item.name;
    item.mimeType = kind == MediaKind::Video ? u"video/mp4"_s : u"image/jpeg"_s;
    item.kind = kind;
    item.capturedAt = timestamp;
    item.width = 4000;
    item.height = 3000;
    item.isFavorite = favorite;
    return item;
}

bool contains(const QRectF &outer, const QRectF &inner, double slack = 1e-6)
{
    return inner.left() >= outer.left() - slack && inner.top() >= outer.top() - slack && inner.right() <= outer.right() + slack &&
           inner.bottom() <= outer.bottom() + slack;
}

} // namespace

class TestCollage : public QObject
{
    Q_OBJECT

    /// Cells lie inside the canvas and do not overlap (prints may: they are laid on top of each other).
    static void expectTidy(const CollageArrangement &layout)
    {
        const QRectF canvas(QPointF(0, 0), layout.canvas);
        for (const auto &cell : layout.cells) {
            QVERIFY(contains(canvas.adjusted(-0.5, -0.5, 0.5, 0.5), cell.frame));
            QVERIFY(cell.crop.left() >= -1e-9 && cell.crop.top() >= -1e-9 && cell.crop.right() <= 1 + 1e-9 &&
                    cell.crop.bottom() <= 1 + 1e-9);
        }
        std::vector<CollageCell> flat;
        for (const auto &cell : layout.cells) {
            if (!cell.isPrint)
                flat.push_back(cell);
        }
        for (size_t i = 0; i < flat.size(); ++i) {
            for (size_t j = i + 1; j < flat.size(); ++j) {
                const QRectF overlap = flat[i].frame.intersected(flat[j].frame);
                QVERIFY(overlap.isEmpty() || overlap.width() < 0.5 || overlap.height() < 0.5);
            }
        }
        if (!layout.titleFrame.isEmpty() && !layout.titleOverPhoto) {
            for (const auto &cell : flat)
                QVERIFY(!cell.frame.adjusted(0.5, 0.5, -0.5, -0.5).intersects(layout.titleFrame));
        }
    }

private Q_SLOTS:
    void everyStyleIsTidyForEveryCount()
    {
        const QList<double> shapes{1.5, 0.75, 1.0, 1.33, 0.56};
        for (const auto style : {CollageStyle::Grid, CollageStyle::Mosaic, CollageStyle::Prints, CollageStyle::Magazine}) {
            for (int count = 1; count <= 12; ++count) {
                QList<double> aspects;
                for (int i = 0; i < count; ++i)
                    aspects.append(shapes[i % 5]);
                for (const QSizeF canvas : {QSizeF(1000, 1000), QSizeF(1200, 1500), QSizeF(1800, 1200)}) {
                    const auto layout = CollageLayouts::layout(style, photos(aspects), canvas, count % 2 == 0);
                    const int expected = std::min(count, collageMaxPhotos(style));
                    QCOMPARE(int(layout.cells.size()), expected);
                    QSet<int> indexes;
                    for (const auto &cell : layout.cells)
                        indexes.insert(cell.index);
                    QCOMPARE(int(indexes.size()), expected);
                    expectTidy(layout);
                    if (QTest::currentTestFailed())
                        return;
                }
            }
        }
    }

    void gridUsesNearlySquareCellsAndAShorterLastRowFillsTheWidth()
    {
        const auto layout = CollageLayouts::layout(CollageStyle::Grid, photos({1, 1, 1, 1, 1}), QSizeF(1000, 1000), false);
        QMap<int, QList<CollageCell>> rows;
        for (const auto &cell : layout.cells)
            rows[int(cell.frame.top())].append(cell);
        QCOMPARE(rows.size(), 2);
        const auto last = rows.last();
        double width = 0;
        for (const auto &cell : last)
            width += cell.frame.width();
        QVERIFY(std::abs(width + 15 * (last.size() - 1) - 920) < 1);
    }

    void mosaicKeepsPhotosCloseToTheirShape()
    {
        const QList<double> aspects{1.5, 1.5, 0.75, 1.0, 1.5, 0.75};
        const auto layout = CollageLayouts::layout(CollageStyle::Mosaic, photos(aspects), QSizeF(1000, 1000), false);
        double bottom = 0;
        for (const auto &cell : layout.cells) {
            const double ratio = (cell.frame.width() / cell.frame.height()) / aspects[cell.index];
            QVERIFY(ratio > 0.6 && ratio < 1.7);
            bottom = std::max(bottom, cell.frame.bottom());
        }
        QVERIFY(std::abs(bottom - 960) < 1); // the rows fill the area to its bottom edge
    }

    void magazineMakesTheFirstPhotoLargestAndPutsTheTitleOnIt()
    {
        const auto layout = CollageLayouts::layout(CollageStyle::Magazine, photos({1.5, 1, 1, 1, 1}), QSizeF(1200, 1500), true);
        const auto &hero = layout.cells.front();
        QCOMPARE(hero.index, 0);
        for (const auto &cell : layout.cells) {
            if (cell.index != 0)
                QVERIFY(cell.frame.width() * cell.frame.height() < hero.frame.width() * hero.frame.height());
        }
        QVERIFY(layout.titleOverPhoto);
        QVERIFY(contains(hero.frame, layout.titleFrame));
    }

    void printsAreSquarePhotosTurnedALittleAndTheSameForTheSameSeed()
    {
        const auto first = CollageLayouts::layout(CollageStyle::Prints, photos({1.5, 0.75, 1, 1.3}), QSizeF(1000, 1000), false, 7);
        const auto again = CollageLayouts::layout(CollageStyle::Prints, photos({1.5, 0.75, 1, 1.3}), QSizeF(1000, 1000), false, 7);
        QVERIFY(first == again);
        for (const auto &cell : first.cells) {
            QVERIFY(cell.isPrint);
            QVERIFY(std::abs(cell.photoFrame.width() - cell.photoFrame.height()) < 0.5);
            QVERIFY(std::abs(cell.rotation) <= 6);
            QVERIFY(contains(cell.frame, cell.photoFrame));
        }
    }

    void cropKeepsTheFocusInView()
    {
        const QRectF face(0.4, 0.1, 0.2, 0.15);
        const auto crop = CollageLayouts::crop(0.75, 1.5, face);
        QVERIFY(std::abs(crop.width() - 1) < 1e-9);
        QVERIFY(std::abs(crop.height() - 0.5) < 1e-9);
        QVERIFY(contains(crop, face));
        const auto right = CollageLayouts::crop(2, 1, QRectF(0.85, 0.3, 0.15, 0.3));
        QVERIFY(std::abs(right.right() - 1) < 1e-9);
        QVERIFY(std::abs(right.width() - 0.5) < 1e-9);
        const auto tall = CollageLayouts::crop(1, 2, QRectF(0, 0.2, 1, 0.8));
        QVERIFY(std::abs(tall.top() - 0.2) < 1e-9);
    }

    void partitionKeepsOrderAndUsesEveryRow()
    {
        QCOMPARE(CollageLayouts::partition({1, 1, 1, 1, 1, 1}, 3), (QList<QList<int>>{{0, 1}, {2, 3}, {4, 5}}));
        QCOMPARE(CollageLayouts::partition({3, 0.5, 0.5}, 3), (QList<QList<int>>{{0}, {1}, {2}}));
        QCOMPARE(CollageLayouts::partition({1, 1}, 5), (QList<QList<int>>{{0}, {1}}));
    }

    void spacingOverridesTheProportions()
    {
        CollageSpacing spacing;
        spacing.margin = 0;
        spacing.gutter = 0;
        const auto layout = CollageLayouts::layout(CollageStyle::Grid, photos({1, 1, 1, 1}), QSizeF(1000, 1000), false, 0, spacing);
        QCOMPARE(layout.cells.front().frame, QRectF(0, 0, 500, 500));
        QCOMPARE(layout.cells.back().frame, QRectF(500, 500, 500, 500));
    }

    void pickerTakesFavouritesAndSpreadsTheRestOverTime()
    {
        std::vector<MediaItem> items;
        for (int i = 1; i <= 40; ++i)
            items.push_back(media(i, day(2025, 6, 1) + i * 3600, i == 33));
        items.push_back(media(99, day(2025, 6, 2), false, MediaKind::Video));
        items.push_back(media(98, day(2025, 6, 2), false, MediaKind::Image, u"Screenshot 1.jpg"_s));
        const auto picked = CollagePicker::pick(items, 6);
        QCOMPARE(picked.size(), size_t(6));
        QCOMPARE(picked.front().fileId, qint64(33));
        for (const auto &item : picked)
            QVERIFY(item.fileId != 99 && item.fileId != 98);
        for (size_t i = 2; i < picked.size(); ++i)
            QVERIFY(picked[i - 1].timestamp() <= picked[i].timestamp());
        QVERIFY(picked.back().timestamp() - picked[1].timestamp() > 20 * 3600);
    }

    void swappingTwoPhotos()
    {
        QCOMPARE(CollagePicker::swapped({1, 2, 3, 4}, 2, 4), (QList<qint64>{1, 4, 3, 2}));
        QCOMPARE(CollagePicker::swapped({1, 2, 3}, 2, 9), (QList<qint64>{1, 2, 3}));
    }

    void stickerWithoutAFaceLiftsEverySubjectButSpecks()
    {
        const std::vector<StickerSubject> subjects{{1, QRectF(0.1, 0.1, 0.4, 0.8), 0.2},
                                                   {2, QRectF(0.6, 0.5, 0.3, 0.4), 0.08},
                                                   {3, QRectF(0.9, 0.9, 0.02, 0.02), 0.0004}};
        QCOMPARE(StickerSubjects::choose(subjects), (QList<int>{1, 2}));
        QCOMPARE(StickerSubjects::choose({subjects[2]}), QList<int>{3});
        QCOMPARE(StickerSubjects::choose({}), QList<int>{});
    }

    void stickerWithAFaceLiftsOnlyThatPerson()
    {
        const std::vector<StickerSubject> subjects{{1, QRectF(0.0, 0.1, 0.4, 0.9), 0.2}, {2, QRectF(0.5, 0.1, 0.4, 0.9), 0.25}};
        QCOMPARE(StickerSubjects::choose(subjects, QRectF(0.1, 0.15, 0.1, 0.1)), QList<int>{1});
        QCOMPARE(StickerSubjects::choose(subjects, QRectF(0.6, 0.15, 0.1, 0.1)), QList<int>{2});
        QCOMPARE(StickerSubjects::choose(subjects, QRectF(0.35, 0.05, 0.1, 0.1)), QList<int>{1});
        QCOMPARE(StickerSubjects::choose(subjects, QRectF(0.42, 0.0, 0.05, 0.05)), QList<int>{});
    }

    void stickerPackNeedsALargeEnoughFaceAndSpreadsOverTime()
    {
        std::vector<MediaItem> items;
        QHash<qint64, QRectF> faces;
        for (int id = 1; id <= 30; ++id) {
            items.push_back(media(id, day(2020, 1, 1) + id * 86'400, id == 5));
            faces.insert(id, QRectF(0.3, 0.2, id % 3 == 0 ? 0.02 : 0.1 + id / 1000.0, 0.1));
        }
        const auto pack = StickerSubjects::packPhotos(items, faces, 8);
        QCOMPARE(pack.size(), 8);
        QVERIFY(pack.contains(5));
        for (const auto id : pack)
            QVERIFY(id % 3 != 0);
        for (int i = 1; i < pack.size(); ++i)
            QVERIFY(faces.value(pack[i - 1]).width() >= faces.value(pack[i]).width());
    }

    void postcardFollowsThePhotosOrientation()
    {
        QCOMPARE(PostcardLayout::forPhoto(1.5).size(), QSizeF(1800, 1200));
        QCOMPARE(PostcardLayout::forPhoto(0.75).size(), QSizeF(1200, 1800));
        QVERIFY(!PostcardLayout::forPhoto(1).isPortrait()); // square photos get a landscape card
    }

    void everythingOnTheBackStaysOnTheCard()
    {
        for (const auto &layout : {PostcardLayout::forPhoto(1.5), PostcardLayout::forPhoto(0.6)}) {
            const QRectF card(QPointF(0, 0), layout.size());
            QVERIFY(contains(card, layout.stampRect()));
            QVERIFY(contains(card, layout.messageRect()));
            QVERIFY(contains(card, layout.headingRect()));
            QVERIFY(layout.messageRect().height() > layout.size().height() * 0.25);
            QVERIFY(!layout.messageRect().intersects(layout.stampRect()));
            const double r = layout.postmarkRadius();
            const QRectF postmark(layout.postmarkCenter().x() - r, layout.postmarkCenter().y() - r, 2 * r, 2 * r);
            QVERIFY(contains(card, postmark));
            for (const auto &line : layout.addressLines()) {
                QVERIFY(card.contains(line.p1()) && card.contains(line.p2()));
                QVERIFY(line.p1().y() > postmark.bottom());
                QVERIFY(line.p1().x() >= layout.messageRect().right() || line.p1().y() > layout.messageRect().bottom());
            }
        }
    }

    void framesLeaveTheEdgeToEdgePhotoAlone()
    {
        const auto layout = PostcardLayout::forPhoto(1.5);
        QCOMPARE(layout.photoRect(PostcardStyle::EdgeToEdge), QRectF(QPointF(0, 0), layout.size()));
        for (const auto style : {PostcardStyle::Classic, PostcardStyle::Airmail, PostcardStyle::Vintage}) {
            const QRectF rect = layout.photoRect(style);
            QVERIFY(rect.left() > 0 && rect.top() > 0 && rect.right() < layout.size().width() &&
                    rect.bottom() < layout.size().height());
        }
        QVERIFY(layout.borderWidth(PostcardStyle::Airmail) > layout.airmailStripeWidth());
    }

    void postcardMessageIsTrimmedAndLimited()
    {
        QCOMPARE(PostcardContent::printedMessage(u"  Hello!\n "_s), u"Hello!"_s);
        QCOMPARE(PostcardContent::printedMessage(QString(900, u'a')).size(), PostcardContent::maximumMessageLength);
        const QString words = PostcardContent::printedMessage(u"word "_s.repeated(200));
        QVERIFY(words.endsWith(u"word…"_s));
        QVERIFY(words.size() <= PostcardContent::maximumMessageLength);
        QStringList lines;
        for (int i = 1; i <= 20; ++i)
            lines.append(QString::number(i));
        QCOMPARE(PostcardContent::printedMessage(lines.join(u'\n')).split(u'\n').size(), 12);
    }

    void greetingNeedsAPlace()
    {
        QVERIFY(PostcardContent::defaultGreeting(u"  "_s).isEmpty());
        QVERIFY(PostcardContent::defaultGreeting(u"Lisbon"_s).contains(u"Lisbon"_s));
    }

    void postcardFolderNamesAreSafeAndDated()
    {
        const CalendarContext utc{QTimeZone::UTC, QLocale(QLocale::English)};
        const QDateTime date(QDate(2026, 11, 25), QTime(12, 0), QTimeZone::UTC);
        QCOMPARE(PostcardFiles::folderName(date, u"Lisbon"_s, 1, utc), u"2026-11-25 Lisbon"_s);
        QCOMPARE(PostcardFiles::folderName(date, u"Lisbon"_s, 3, utc), u"2026-11-25 Lisbon 3"_s);
        QCOMPARE(PostcardFiles::folderName(date, u"a/b:c\nd"_s, 1, utc), u"2026-11-25 a b c d"_s);
        QVERIFY(PostcardFiles::folderName(date, u".."_s, 1, utc).startsWith(u"2026-11-25 "_s));
        QVERIFY(!PostcardFiles::folderName(date, u".."_s, 1, utc).endsWith(u"."_s));
        QCOMPARE(PostcardFiles::sanitized(QString(100, u'x')).size(), 60);
        QVERIFY(PostcardFiles::frontFileName() < PostcardFiles::backFileName());
    }
};

QTEST_GUILESS_MAIN(TestCollage)
#include "test_collage.moc"
