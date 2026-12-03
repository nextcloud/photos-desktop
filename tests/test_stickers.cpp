// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The sticker book and the manual cut-out (Apple §15.8.2): the Apple app's book format, imports, masks and styles.

#include "core/StickerBook.h"

#include <QDir>
#include <QFile>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTest>

#include <algorithm>

using namespace ncp::core;
using namespace Qt::StringLiterals;

namespace {
QImage photo()
{
    QImage image(400, 300, QImage::Format_RGB32);
    image.fill(QColor(u"#3366cc"_s));
    return image;
}

std::vector<StickerStroke> square()
{
    StickerStroke lasso;
    lasso.kind = StickerStroke::Kind::Lasso;
    lasso.points << QPointF(0.25, 0.25) << QPointF(0.75, 0.25) << QPointF(0.75, 0.75) << QPointF(0.25, 0.75);
    return {lasso};
}
} // namespace

class TestStickers : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void maskFollowsLassoBrushAndEraser()
    {
        auto strokes = square();
        StickerStroke erase;
        erase.kind = StickerStroke::Kind::Erase;
        erase.width = 0.1;
        erase.points << QPointF(0.5, 0.3) << QPointF(0.5, 0.7);
        StickerStroke brush;
        brush.kind = StickerStroke::Kind::Brush;
        brush.width = 0.05;
        brush.points << QPointF(0.9, 0.1) << QPointF(0.9, 0.2);
        strokes.push_back(erase);
        strokes.push_back(brush);
        const QImage mask = StickerCutout::mask(QSize(400, 300), strokes);
        QCOMPARE(qGray(mask.pixel(120, 150)), 255); // inside the lasso
        QCOMPARE(qGray(mask.pixel(10, 10)), 0);     // outside
        QCOMPARE(qGray(mask.pixel(200, 150)), 0);   // erased
        QCOMPARE(qGray(mask.pixel(360, 45)), 255);  // brushed
    }

    void stickerIsCroppedTransparentAndAtMost1024()
    {
        const QImage photo4k(4000, 3000, QImage::Format_RGB32);
        const QImage mask = StickerCutout::mask(photo4k.size(), square());
        for (const auto &style : StickerCutout::styles()) {
            const QImage sticker = StickerCutout::make(photo4k, mask, style);
            QVERIFY(!sticker.isNull());
            QVERIFY(std::max(sticker.width(), sticker.height()) <= 1024);
            QVERIFY(sticker.hasAlphaChannel());
            QCOMPARE(qAlpha(sticker.pixel(0, 0)), 0); // the corner is transparent
            QCOMPARE(qAlpha(sticker.pixel(sticker.width() / 2, sticker.height() / 2)), 255);
        }
        const QImage outline = StickerCutout::make(photo(), StickerCutout::mask(QSize(400, 300), square()), u"outline"_s);
        const QImage cutout = StickerCutout::make(photo(), StickerCutout::mask(QSize(400, 300), square()), u"cutout"_s);
        QVERIFY(outline.width() > cutout.width()); // the white border takes room
        QVERIFY(StickerCutout::make(photo(), StickerCutout::mask(QSize(400, 300), {}), u"outline"_s).isNull());
    }

    void strokesComeFromJson()
    {
        const auto array = QJsonDocument::fromJson("[{\"kind\":\"brush\",\"width\":0.02,\"points\":[[0.1,0.2],[0.3,0.4]]},"
                                                "{\"kind\":\"lasso\",\"points\":[]}]").array();
        const auto strokes = StickerCutout::strokesFromJson(array);
        QCOMPARE(strokes.size(), size_t(1));
        QCOMPARE(strokes[0].kind, StickerStroke::Kind::Brush);
        QCOMPARE(strokes[0].points.size(), 2);
    }

    void bookUsesTheAppleFormat()
    {
        QTemporaryDir dir;
        StickerBook book(dir.filePath(u"stickers"_s));
        const auto added = book.add(photo(), 42, {}, u"outline"_s);
        QVERIFY(added);
        QVERIFY(QFile::exists(book.path(*added)));
        QCOMPARE(added->fileName(), added->id.toString(QUuid::WithoutBraces).toUpper() + u".png"_s);
        QFile list(dir.filePath(u"stickers/stickers.json"_s));
        QVERIFY(list.open(QIODevice::ReadOnly));
        const auto entry = QJsonDocument::fromJson(list.readAll()).array().first().toObject();
        QCOMPARE(entry.value(u"id"_s).toString(), added->id.toString(QUuid::WithoutBraces).toUpper());
        QCOMPARE(entry.value(u"sourceFileId"_s).toInt(), 42);
        QCOMPARE(entry.value(u"style"_s).toString(), u"outline"_s);
        // Seconds since 2001 (Foundation's reference date), as the Apple app writes them.
        const double since2001 = entry.value(u"createdAt"_s).toDouble();
        QVERIFY(std::abs(since2001 + 978'307'200 - QDateTime::currentSecsSinceEpoch()) < 60);
        QVERIFY(!entry.contains(u"pack"_s));
        QCOMPARE(book.load().size(), 1);
        book.remove({added->id});
        QVERIFY(book.load().isEmpty());
        QVERIFY(!QFile::exists(book.path(*added)));
    }

    void importsAnAppleBookFolderAndLoosePngs()
    {
        QTemporaryDir dir;
        // A sticker book folder from the Apple app: two stickers, one of Anna's pack.
        const QString apple = dir.filePath(u"apple"_s);
        QDir().mkpath(apple);
        const QString idA = u"0E1D2C3B-4A59-4687-9A6B-7C8D9E0F1A2B"_s;
        const QString idB = u"1E1D2C3B-4A59-4687-9A6B-7C8D9E0F1A2B"_s;
        photo().save(apple + u'/' + idA + u".png"_s);
        photo().save(apple + u'/' + idB + u".png"_s);
        QJsonArray list{QJsonObject{{u"id"_s, idA}, {u"createdAt"_s, 785'000'000.0}, {u"pack"_s, u"Anna"_s}, {u"style"_s, u"outline"_s},
                                    {u"width"_s, 400}, {u"height"_s, 300}},
                        QJsonObject{{u"id"_s, idB}, {u"createdAt"_s, 786'000'000.0}, {u"style"_s, u"comic"_s}, {u"width"_s, 400},
                                    {u"height"_s, 300}}};
        QFile file(apple + u"/stickers.json"_s);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(QJsonDocument(list).toJson());
        file.close();
        const QString loose = dir.filePath(u"loose.png"_s);
        photo().save(loose);

        StickerBook book(dir.filePath(u"book"_s));
        QCOMPARE(book.importPaths({apple, loose}), 3);
        QCOMPARE(book.importPaths({apple}), 0); // the same ids again
        const auto stickers = book.load();
        QCOMPARE(stickers.size(), 3);
        QCOMPARE(book.packs(), QStringList{u"Anna"_s});
        const auto anna = std::find_if(stickers.begin(), stickers.end(), [&](const Sticker &s) { return s.pack == u"Anna"; });
        QCOMPARE(anna->id, QUuid::fromString(idA));
        QCOMPARE(anna->createdAt.toSecsSinceEpoch(), qint64(785'000'000 + 978'307'200));
    }

    void importStoresEveryStickerAsARealPng()
    {
        QTemporaryDir dir;
        // A JPEG, and a JPEG that only carries a .png name: both are re-encoded, a real PNG is copied as is.
        const QString jpeg = dir.filePath(u"photo.jpg"_s);
        const QString disguised = dir.filePath(u"disguised.png"_s);
        const QString png = dir.filePath(u"real.png"_s);
        QVERIFY(photo().save(jpeg, "JPEG"));
        QVERIFY(photo().save(disguised, "JPEG"));
        QVERIFY(photo().save(png, "PNG"));
        StickerBook book(dir.filePath(u"book"_s));
        QCOMPARE(book.importPaths({jpeg, disguised, png}), 3);
        for (const auto &sticker : book.load()) {
            QCOMPARE(QImageReader::imageFormat(book.path(sticker)), QByteArray("png"));
        }
        QFile original(png);
        QVERIFY(original.open(QIODevice::ReadOnly));
        const QByteArray pngBytes = original.readAll();
        const auto stickers = book.load();
        QVERIFY(std::any_of(stickers.begin(), stickers.end(), [&](const Sticker &s) {
            QFile f(book.path(s));
            return f.open(QIODevice::ReadOnly) && f.readAll() == pngBytes;
        }));
    }

    void segmentationIsNotAvailableWithoutWindowsAi()
    {
        QVERIFY(!StickerSegmenter::isAvailable());
        QVERIFY(StickerSegmenter::segment(photo()).isNull());
        QVERIFY(!StickerSegmenter::unavailableReason().isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestStickers)
#include "test_stickers.moc"
