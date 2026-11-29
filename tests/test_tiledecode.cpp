// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// memory-perf: previews decoded to the size a tile shows them at (SPEC §12).

#include "domain/TileDecode.h"
#include "media/Decoders.h"
#include "media/ImagePipeline.h"
#include "media/MemoryImageCache.h"

#include <QTemporaryDir>
#include <QTest>

using namespace ncp;
using namespace ncp::domain;
using namespace Qt::StringLiterals;

class TestTileDecode : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void stepsAreAFifthApart()
    {
        QCOMPARE(TileDecode::step(1), 64);
        QCOMPARE(TileDecode::step(64), 64);
        QCOMPARE(TileDecode::step(65), 80);
        QCOMPARE(TileDecode::step(130), 160);
        QCOMPARE(TileDecode::step(257), 320);
        QCOMPARE(TileDecode::step(460), 512); // 5 columns at 2×
        QCOMPARE(TileDecode::step(513), 640);
        QCOMPARE(TileDecode::step(1100), 1280);
        // Every step is at most a quarter larger than what it is for.
        for (int pixels = 65; pixels < 3000; ++pixels) {
            const int s = TileDecode::step(pixels);
            QVERIFY(s >= pixels);
            QVERIFY2(s * 4 <= pixels * 5 + 4 * 16, qPrintable(QString::number(pixels)));
        }
    }

    void decodedSizeFillsOrFits()
    {
        // A 1024 × 768 preview for a 460 px square tile: the shorter side covers the tile.
        QCOMPARE(TileDecode::decodedSize({1024, 768}, 460, true, 1024), QSize(614, 460));
        // Fitted (letterboxed): the longer side is the tile's.
        QCOMPARE(TileDecode::decodedSize({1024, 768}, 460, false, 1024), QSize(460, 345));
        // Portrait.
        QCOMPARE(TileDecode::decodedSize({768, 1024}, 460, true, 1024), QSize(460, 614));
        // Never larger than the picture, never longer than the bucket (a panorama).
        QCOMPARE(TileDecode::decodedSize({256, 192}, 460, true, 256), QSize(256, 192));
        QCOMPARE(TileDecode::decodedSize({4000, 500}, 460, true, 1024), QSize(1024, 128));
        QCOMPARE(TileDecode::decodedSize({1024, 768}, 0, true, 1024), QSize(1024, 768));
    }

    void largerDecodesAreReusedWhenCheap()
    {
        QVERIFY(TileDecode::reusable(512, 512));
        QVERIFY(TileDecode::reusable(512, 384));
        QVERIFY(!TileDecode::reusable(512, 320)); // 2.5× the pixels: decoded again
        QVERIFY(!TileDecode::reusable(384, 512)); // smaller: never
    }

    void decoderScalesToTheTile()
    {
        QTemporaryDir dir;
        QImage source(1024, 768, QImage::Format_RGB32);
        source.fill(Qt::darkCyan);
        const QString jpeg = dir.filePath(u"p.jpg"_s);
        const QString png = dir.filePath(u"p.png"_s);
        QVERIFY(source.save(jpeg));
        QVERIFY(source.save(png));
        for (const QString &path : {jpeg, png}) {
            QCOMPARE(media::decodeFileForTile(path, 1024, 460, true).size(), QSize(614, 460));
            QCOMPARE(media::decodeFileForTile(path, 1024, 460, false).size(), QSize(460, 345));
            QCOMPARE(media::decodeFileForTile(path, 1024, 0, true).size(), QSize(1024, 768));
            QCOMPARE(media::decodeFile(path, 256).size(), QSize(256, 192));
        }
        QCOMPARE(media::scaleForTile(source, 1024, 256, true).size(), QSize(342, 256));
    }

    void theMemoryCacheTellsWhatLeaves()
    {
        media::MemoryImageCache cache(3 * 100 * 100 * 4);
        QStringList gone;
        cache.setRemovalHandler([&gone](const QString &key, qint64) { gone.append(key); });
        QImage image(100, 100, QImage::Format_RGB32);
        cache.insert(u"a"_s, image, 1);
        cache.insert(u"b"_s, image, 2);
        cache.insert(u"c"_s, image, 3);
        QVERIFY(gone.isEmpty());
        cache.insert(u"d"_s, image, 4); // over the budget: the least recently used goes
        QCOMPARE(gone, QStringList{u"a"_s});
        cache.remove(u"c"_s);
        QCOMPARE(gone.last(), u"c"_s);
        cache.clear();
        QCOMPARE(gone.size(), 4);
    }

    void thePipelineServesCheapLargerDecodes()
    {
        QTemporaryDir dir;
        media::ImagePipeline pipeline(dir.path(), net::ServerConnection(QUrl(u"http://localhost:1"_s), u"a"_s, u"a"_s, u"x"_s));
        media::ImageKey big{42, u"e"_s, 1024};
        big.side = 512;
        QImage image(683, 512, QImage::Format_RGB32);
        pipeline.insert(big, image);
        media::ImageKey smaller = big;
        smaller.side = 384;
        QString used;
        QCOMPARE(pipeline.cached(smaller, &used).size(), image.size());
        QCOMPARE(used, big.cacheKey());
        media::ImageKey tiny = big;
        tiny.side = 256; // twice as large: not served, decoded again
        QVERIFY(pipeline.cached(tiny).isNull());
        media::ImageKey fitted = smaller;
        fitted.fill = false; // another mode
        QVERIFY(pipeline.cached(fitted).isNull());
        // Any decode is a placeholder while the right one loads.
        QCOMPARE(pipeline.bestCached(42, u"e"_s, 1024).size(), image.size());
        QVERIFY(pipeline.bestCached(42, u"other"_s, 1024).isNull());
    }
};

QTEST_MAIN(TestTileDecode)
#include "test_tiledecode.moc"
