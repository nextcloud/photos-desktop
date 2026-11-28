// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "domain/Cleanup.h"

#include <QTest>

using namespace ncp;
using namespace ncp::domain;
using namespace Qt::StringLiterals;

namespace {
MediaItem item(FileId id, const QString &path, qint64 size, std::optional<double> captured = 1000, int w = 4000, int h = 3000)
{
    MediaItem m;
    m.fileId = id;
    m.path = path;
    m.name = path.section(u'/', -1);
    m.size = size;
    m.capturedAt = captured;
    m.width = w;
    m.height = h;
    m.mimeType = u"image/jpeg"_s;
    m.modifiedAt = 500;
    return m;
}
} // namespace

class TestCleanup : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void duplicateGroups()
    {
        std::vector<MediaItem> items{
            item(1, u"/Photos/b/IMG_1.jpg"_s, 2000), item(2, u"/Photos/a/IMG_1.jpg"_s, 2000),
            item(3, u"/Photos/c/IMG_1 (2).jpg"_s, 2000, 1000.7), // same capture second
            item(4, u"/Photos/x.jpg"_s, 2000, 1001),              // another second
            item(5, u"/Photos/y.jpg"_s, 900, 50), item(6, u"/Photos/z.jpg"_s, 900, 50),
            item(7, u"/Photos/nodate.jpg"_s, 2000, std::nullopt), item(8, u"/Photos/nodate2.jpg"_s, 2000, std::nullopt),
            item(9, u"/Photos/other-size.jpg"_s, 2000, 1000, 3000, 4000),
        };
        const auto groups = Duplicates::groups(items);
        QCOMPARE(groups.size(), size_t(2));
        QCOMPARE(groups[0].items, (QList<FileId>{2, 1, 3})); // by path
        QCOMPARE(groups[0].wastedBytes, qint64(4000));
        QCOMPARE(groups[1].items, (QList<FileId>{5, 6}));
    }

    void keeper()
    {
        auto a = item(1, u"/Photos/a.jpg"_s, 10);
        auto b = item(2, u"/Photos/b.jpg"_s, 10);
        auto c = item(3, u"/Photos/c.jpg"_s, 10);
        // The only favourite.
        b.isFavorite = true;
        auto k = Duplicates::keeper({a, b, c});
        QCOMPARE(k->fileId, FileId(2));
        QCOMPARE(k->reason, Duplicates::KeepReason::Favorite);
        b.isFavorite = false;
        // The user's own file when the others are shared with them.
        a.mountType = u"shared"_s;
        c.mountType = u"shared"_s;
        k = Duplicates::keeper({a, b, c});
        QCOMPARE(k->fileId, FileId(2));
        QCOMPARE(k->reason, Duplicates::KeepReason::OwnFile);
        a.mountType.clear();
        c.mountType.clear();
        // The one on the server the longest.
        c.uploadedAt = 10;
        k = Duplicates::keeper({a, b, c});
        QCOMPARE(k->fileId, FileId(3));
        QCOMPARE(k->reason, Duplicates::KeepReason::Oldest);
        c.uploadedAt.reset();
        // No difference: the first by path.
        k = Duplicates::keeper({c, b, a});
        QCOMPARE(k->fileId, FileId(1));
        QCOMPARE(k->reason, Duplicates::KeepReason::FirstByPath);
        QVERIFY(!Duplicates::keeper({}));
    }

    void freeUpSpace()
    {
        auto shot = item(1, u"/Photos/Screenshot 2026-01-01.png"_s, 500);
        shot.mimeType = u"image/png"_s;
        auto german = item(2, u"/Photos/Bildschirmfoto 2026.jpg"_s, 400);
        auto phonePng = item(3, u"/Photos/IMG_1.PNG"_s, 300, 1000, 1179, 2556);
        phonePng.mimeType = u"image/png"_s;
        auto locatedPng = phonePng;
        locatedPng.fileId = 4;
        locatedPng.latitude = 48.0;
        locatedPng.longitude = 2.0;
        auto drawing = item(5, u"/Photos/drawing.png"_s, 300, 1000, 1000, 1000);
        drawing.mimeType = u"image/png"_s;
        auto recording = item(6, u"/Photos/Screen Recording 1.mov"_s, 500ll << 20);
        recording.kind = MediaKind::Video;
        auto bigVideo = item(7, u"/Photos/holiday.mp4"_s, 200ll << 20);
        bigVideo.kind = MediaKind::Video;
        auto smallVideo = item(8, u"/Photos/clip.mp4"_s, 20ll << 20);
        smallVideo.kind = MediaKind::Video;
        auto readOnly = item(9, u"/Photos/Screenshot 2.png"_s, 100);
        readOnly.permissions.raw = u"RG"_s;
        auto archived = item(10, u"/Photos/Screenshot 3.png"_s, 100);
        archived.isArchived = true;

        QVERIFY(Cleanup::isScreenshot(shot));
        QVERIFY(Cleanup::isScreenshot(german));
        QVERIFY(Cleanup::isScreenshot(phonePng));
        QVERIFY(!Cleanup::isScreenshot(locatedPng));
        QVERIFY(!Cleanup::isScreenshot(drawing));
        QVERIFY(Cleanup::isScreenRecording(recording));
        QVERIFY(Cleanup::isLargeVideo(bigVideo));
        QVERIFY(!Cleanup::isLargeVideo(smallVideo));

        const auto result = Cleanup::candidates(
            {shot, german, phonePng, locatedPng, drawing, recording, bigVideo, smallVideo, readOnly, archived});
        QCOMPARE(result.size(), size_t(3));
        QCOMPARE(result[0].category, Cleanup::Category::Screenshots);
        QCOMPARE(result[0].items.size(), size_t(3));
        QCOMPARE(result[0].items.front().fileId, FileId(1)); // largest first
        QCOMPARE(result[1].category, Cleanup::Category::ScreenRecordings);
        QCOMPARE(result[2].category, Cleanup::Category::LargeVideos); // the recording is not counted again
        QCOMPARE(result[2].items.size(), size_t(1));
        QCOMPARE(result[2].totalBytes(), 200ll << 20);
    }

    void totalsCountEachFileOnce()
    {
        QCOMPARE(cleanUpBytes({{1, 100}, {2, 50}, {1, 100}}), qint64(150));
    }
};

QTEST_GUILESS_MAIN(TestCleanup)
#include "test_cleanup.moc"
