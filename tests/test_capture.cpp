// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// capture: the Library's layer of photos not backed up yet (SPEC §7.17.5), the Upload dialog's request summary
// (SPEC-2026-11-27 §8.4) and the rules of Free up space (SPEC-2026-11-27 §8.1.6).

#include "core/CaptureLocalLayer.h"
#include "core/CaptureUploadRouter.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

using namespace ncp;
using namespace Qt::StringLiterals;
using core::CaptureLocalLayer;

namespace {
store::GridItem serverItem(FileId id, double t, bool video = false)
{
    store::GridItem item;
    item.fileId = id;
    item.timestamp = t;
    item.isVideo = video;
    return item;
}

CaptureLocalLayer::Entry localEntry(const QString &name, double t, bool checked = true, bool video = false)
{
    CaptureLocalLayer::Entry entry;
    entry.sourceId = u"folder:a"_s;
    entry.relativePath = name;
    entry.path = u"/pics/"_s + name;
    entry.checked = checked;
    entry.item.fileId = CaptureLocalLayer::idFor(entry.sourceId, name);
    entry.item.timestamp = t;
    entry.item.isVideo = video;
    entry.item.collectionPath = entry.path;
    entry.item.backup = store::GridItem::Backup::NotBackedUp;
    return entry;
}

store::MediaFilter timeline(store::MediaFilter::Kind kind = store::MediaFilter::Kind::All)
{
    store::MediaFilter filter;
    filter.source = store::MediaFilter::Source::Timeline;
    filter.kind = kind;
    return filter;
}
} // namespace

class TestCapture : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void localIdsAreStableAndNegative()
    {
        const FileId a = CaptureLocalLayer::idFor(u"folder:a"_s, u"2026/IMG_1.JPG"_s);
        QVERIFY(a < 0);
        QVERIFY(-a < (qint64(1) << 53)); // exact as a JavaScript number in QML
        QCOMPARE(qint64(double(a)), a);
        QCOMPARE(a, CaptureLocalLayer::idFor(u"folder:a"_s, u"2026/IMG_1.JPG"_s));
        QVERIFY(a != CaptureLocalLayer::idFor(u"folder:a"_s, u"2026/IMG_2.JPG"_s));
        QVERIFY(a != CaptureLocalLayer::idFor(u"folder:b"_s, u"2026/IMG_1.JPG"_s));
    }

    void mergesByTime()
    {
        const std::vector<store::GridItem> server{serverItem(3, 300), serverItem(2, 200), serverItem(1, 100)};
        const CaptureLocalLayer::Snapshot local{localEntry(u"c"_s, 350), localEntry(u"b"_s, 250), localEntry(u"a"_s, 50)};
        const auto merged = CaptureLocalLayer::merge(server, local, timeline());
        QCOMPARE(merged.size(), size_t(6));
        QCOMPARE(merged[0].fileId, local[0].item.fileId);
        QCOMPARE(merged[1].fileId, 3);
        QCOMPARE(merged[2].fileId, local[1].item.fileId);
        QCOMPARE(merged[3].fileId, 2);
        QCOMPARE(merged[4].fileId, 1);
        QCOMPARE(merged[5].fileId, local[2].item.fileId);
        for (size_t i = 1; i < merged.size(); ++i)
            QVERIFY(merged[i - 1].timestamp >= merged[i].timestamp);
    }

    void onlyTheLibraryShowsThem()
    {
        const std::vector<store::GridItem> server{serverItem(1, 100)};
        const CaptureLocalLayer::Snapshot local{localEntry(u"a"_s, 200), localEntry(u"v"_s, 150, true, true)};
        store::MediaFilter album;
        album.source = store::MediaFilter::Source::Album;
        QCOMPARE(CaptureLocalLayer::merge(server, local, album).size(), size_t(1));
        auto favorites = timeline();
        favorites.favoritesOnly = true;
        QCOMPARE(CaptureLocalLayer::merge(server, local, favorites).size(), size_t(1));
        // Photos / Videos filters keep their kind.
        QCOMPARE(CaptureLocalLayer::merge(server, local, timeline(store::MediaFilter::Kind::Photos)).size(), size_t(2));
        const auto videos = CaptureLocalLayer::merge({}, local, timeline(store::MediaFilter::Kind::Videos));
        QCOMPARE(videos.size(), size_t(1));
        QVERIFY(videos[0].isVideo);
    }

    void uncheckedFilesAtAServerSecondAreLeftOut()
    {
        // Not checked by the backup yet and a server photo of the same capture second: most likely that photo.
        const std::vector<store::GridItem> server{serverItem(1, 1000.4)};
        const CaptureLocalLayer::Snapshot unchecked{localEntry(u"a"_s, 1000.9, false)};
        QCOMPARE(CaptureLocalLayer::merge(server, unchecked, timeline()).size(), size_t(1));
        // Once the backup asked the server and did not find it, it is shown.
        const CaptureLocalLayer::Snapshot checked{localEntry(u"a"_s, 1000.9, true)};
        QCOMPARE(CaptureLocalLayer::merge(server, checked, timeline()).size(), size_t(2));
        // Another second: shown either way.
        const CaptureLocalLayer::Snapshot other{localEntry(u"a"_s, 1002, false)};
        QCOMPARE(CaptureLocalLayer::merge(server, other, timeline()).size(), size_t(2));
    }

    void mergeIsFast()
    {
        std::vector<store::GridItem> server;
        CaptureLocalLayer::Snapshot local;
        for (int i = 0; i < 100'000; ++i)
            server.push_back(serverItem(i + 1, 2'000'000.0 - i * 10));
        for (int i = 0; i < 20'000; ++i)
            local.push_back(localEntry(QString::number(i), 2'000'000.0 - i * 50 - 3, i % 2 == 0));
        QElapsedTimer timer;
        timer.start();
        const auto merged = CaptureLocalLayer::merge(server, local, timeline());
        const auto ms = timer.elapsed();
        QVERIFY(merged.size() >= server.size() + local.size() / 2);
        qInfo() << "merge of 100000 + 20000 rows:" << ms << "ms";
        QVERIFY(ms < 1000);
    }

    void uploadSummary()
    {
        QTemporaryDir dir;
        QDir(dir.path()).mkpath(u"Trip"_s);
        for (const QString &name : {u"a.jpg"_s, u"Trip/b.heic"_s, u"Trip/c.mov"_s, u"notes.txt"_s}) {
            QFile file(dir.filePath(name));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("12345");
        }
        const auto summary = core::CaptureUploadRouter::summarize({dir.filePath(u"a.jpg"_s), dir.filePath(u"Trip"_s),
                                                                   dir.filePath(u"notes.txt"_s)});
        QCOMPARE(summary.count, 3);
        QCOMPARE(summary.photos, 2);
        QCOMPARE(summary.videos, 1);
        QCOMPARE(summary.bytes, 15);
        QCOMPARE(summary.names.first(), u"a.jpg"_s);
    }
};

QTEST_GUILESS_MAIN(TestCapture)
#include "test_capture.moc"
