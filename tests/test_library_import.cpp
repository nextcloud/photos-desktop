// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Import Library… (Apple §15.7): Takeout sidecar rules, the iCloud Photos export, plans over folders and ZIP parts, and
// the import's matching rules on top of the backup matcher.

#include "backup/LibraryImportFiles.h"
#include "backup/LibraryImportICloud.h"
#include "backup/LibraryImportJob.h"
#include "backup/LibraryImportPlan.h"
#include "backup/LibraryImportTakeout.h"
#include "backup/LibraryImportZip.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTest>

#include <cmath>

using namespace ncp;
using namespace ncp::backup;
using namespace Qt::StringLiterals;

static QByteArray sidecarJson(qint64 taken, double lat = 0, double lon = 0, const QString &description = {}, bool favorite = false,
                              bool trashed = false, bool archived = false)
{
    QJsonObject json{{u"title"_s, u"x"_s},
                     {u"photoTakenTime"_s, QJsonObject{{u"timestamp"_s, QString::number(taken)}}},
                     {u"geoData"_s, QJsonObject{{u"latitude"_s, lat}, {u"longitude"_s, lon}, {u"altitude"_s, 0.0}}},
                     {u"description"_s, description}};
    if (favorite)
        json[u"favorited"_s] = true;
    if (trashed)
        json[u"trashed"_s] = true;
    if (archived)
        json[u"archived"_s] = true;
    return QJsonDocument(json).toJson();
}

/// The files of a small export: path → content.
static QList<std::pair<QString, QByteArray>> takeoutFiles()
{
    const QString longName = u"PXL_20240614_100509123.PORTRAIT.ORIGINAL_with_a_long_tail.jpg"_s;
    return {
        {u"Takeout/Google Photos/Photos from 2024/IMG_0001.jpg"_s, QByteArray(100, 'a')},
        {u"Takeout/Google Photos/Photos from 2024/IMG_0001.jpg.json"_s, sidecarJson(1718359509, 38.7, -9.1, u"Lisbon at noon"_s, true)},
        // A copy: the suffix comes after the extension in the sidecar's name.
        {u"Takeout/Google Photos/Photos from 2024/IMG_0001(1).jpg"_s, QByteArray(101, 'b')},
        {u"Takeout/Google Photos/Photos from 2024/IMG_0001.jpg(1).json"_s, sidecarJson(1718359600)},
        // Edited copy and Live Photo video share the original's sidecar (supplemental-metadata, cut short).
        {u"Takeout/Google Photos/Photos from 2024/IMG_0002.HEIC"_s, QByteArray(102, 'c')},
        {u"Takeout/Google Photos/Photos from 2024/IMG_0002-edited.HEIC"_s, QByteArray(103, 'd')},
        {u"Takeout/Google Photos/Photos from 2024/IMG_0002.MP4"_s, QByteArray(104, 'e')},
        {u"Takeout/Google Photos/Photos from 2024/IMG_0002.HEIC.supplemental-meta.json"_s, sidecarJson(1718360000)},
        // A truncated sidecar name.
        {u"Takeout/Google Photos/Photos from 2024/"_s + longName, QByteArray(105, 'f')},
        {u"Takeout/Google Photos/Photos from 2024/"_s + longName.left(46) + u".json"_s, sidecarJson(1718361000)},
        // Trashed by its sidecar; archived goes to the archive.
        {u"Takeout/Google Photos/Photos from 2024/gone.jpg"_s, QByteArray(10, 'g')},
        {u"Takeout/Google Photos/Photos from 2024/gone.jpg.json"_s, sidecarJson(1718362000, 0, 0, {}, false, true)},
        {u"Takeout/Google Photos/Photos from 2024/hidden.jpg"_s, QByteArray(11, 'h')},
        {u"Takeout/Google Photos/Photos from 2024/hidden.jpg.json"_s, sidecarJson(1718363000, 0, 0, {}, false, false, true)},
        // An album folder with its title; the same photo as in the year folder (imported once, in the album).
        {u"Takeout/Google Photos/Trip/metadata.json"_s, QJsonDocument(QJsonObject{{u"title"_s, u"Lisbon Trip"_s}}).toJson()},
        {u"Takeout/Google Photos/Trip/IMG_0001.jpg"_s, QByteArray(100, 'a')},
        {u"Takeout/Google Photos/Trip/IMG_0001.jpg.json"_s, sidecarJson(1718359509, 38.7, -9.1, u"Lisbon at noon"_s, true)},
        // The trash folder and an unsupported file.
        {u"Takeout/Google Photos/Trash/old.jpg"_s, QByteArray(12, 'i')},
        {u"Takeout/Google Photos/Photos from 2024/notes.docx"_s, QByteArray(13, 'j')},
        {u"Takeout/archive_browser.html"_s, QByteArray(14, 'k')},
    };
}

static void writeTree(const QString &root, const QList<std::pair<QString, QByteArray>> &files)
{
    for (const auto &[path, content] : files) {
        const QString full = QDir(root).filePath(path);
        QDir().mkpath(QFileInfo(full).absolutePath());
        QFile file(full);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(content);
    }
}

static const LibraryImportItem *byName(const LibraryImportPlan &plan, const QString &name)
{
    for (const auto &item : plan.items) {
        if (item.name == name)
            return &item;
    }
    return nullptr;
}

class TestLibraryImport : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    // MARK: Sidecar rules

    void matchesSidecars()
    {
        using namespace LibraryImportTakeout;
        const auto sidecars = index({u"IMG_1.jpg.json"_s, u"IMG_1.jpg(1).json"_s, u"IMG_2.HEIC.supplemental-metadata.json"_s,
                                     u"IMG_3.jpg.s.json"_s, u"VERY_LONG_NAME_OF_A_PHOTO_FROM_SOME_CAMERA_1234.json"_s, u"IMG_4.json"_s,
                                     u"metadata.json"_s});
        QCOMPARE(sidecar(u"IMG_1.jpg"_s, sidecars).value_or(QString()), u"IMG_1.jpg.json"_s);
        QCOMPARE(sidecar(u"IMG_1(1).jpg"_s, sidecars).value_or(QString()), u"IMG_1.jpg(1).json"_s);
        QCOMPARE(sidecar(u"IMG_1-edited.jpg"_s, sidecars).value_or(QString()), u"IMG_1.jpg.json"_s);
        QCOMPARE(sidecar(u"IMG_2.HEIC"_s, sidecars).value_or(QString()), u"IMG_2.HEIC.supplemental-metadata.json"_s);
        QCOMPARE(sidecar(u"IMG_2.MOV"_s, sidecars).value_or(QString()), u"IMG_2.HEIC.supplemental-metadata.json"_s);
        QCOMPARE(sidecar(u"IMG_3.jpg"_s, sidecars).value_or(QString()), u"IMG_3.jpg.s.json"_s);
        QCOMPARE(sidecar(u"VERY_LONG_NAME_OF_A_PHOTO_FROM_SOME_CAMERA_1234567.jpg"_s, sidecars).value_or(QString()),
                 u"VERY_LONG_NAME_OF_A_PHOTO_FROM_SOME_CAMERA_1234.json"_s);
        QCOMPARE(sidecar(u"IMG_4.jpg"_s, sidecars).value_or(QString()), u"IMG_4.json"_s);
        QVERIFY(!sidecar(u"IMG_9.jpg"_s, sidecars));
    }

    void readsSidecars()
    {
        const auto parsed = LibraryImportTakeout::read(sidecarJson(1718359509, 38.7, -9.1, u"  Hi  "_s, true));
        QVERIFY(parsed);
        QCOMPARE(parsed->metadata.takenAt.value_or(0), 1718359509.0);
        QCOMPARE(parsed->metadata.latitude.value_or(0), 38.7);
        QVERIFY(!parsed->metadata.altitude); // 0 means none
        QCOMPARE(parsed->metadata.caption, u"Hi"_s);
        QVERIFY(parsed->metadata.favorite);
        // (0, 0) is "no position".
        QVERIFY(!LibraryImportTakeout::read(sidecarJson(1))->metadata.hasLocation());
        QVERIFY(!LibraryImportTakeout::read("not json"));
        QCOMPARE(LibraryImportTakeout::albumTitle("{\"albumData\":{\"title\":\" Old \"}}").value_or(QString()), u"Old"_s);
        QVERIFY(!LibraryImportTakeout::albumTitle(sidecarJson(1)));
        QVERIFY(LibraryImportTakeout::isYearFolder(u"Photos from 2019"_s));
        QVERIFY(LibraryImportTakeout::isYearFolder(u"Fotos von 2019"_s));
        QVERIFY(!LibraryImportTakeout::isYearFolder(u"Trip 2019 Lisbon"_s));
    }

    // MARK: Plans

    void plansTakeoutFolder()
    {
        QTemporaryDir dir;
        writeTree(dir.path(), takeoutFiles());
        const auto files = LibraryImportFiles::open({dir.path()});
        // Everything up to Takeout/ is stripped.
        QVERIFY(std::any_of(files->files().begin(), files->files().end(),
                            [](const auto &f) { return f.path == u"Google Photos/Trip/metadata.json"; }));
        const auto plan = LibraryImportPlanner::plan(*files);
        checkTakeoutPlan(plan);
    }

    void plansZipParts()
    {
        if (!LibraryImportZip::available())
            QSKIP("built without minizip");
        QTemporaryDir dir;
        auto all = takeoutFiles();
        // A split export: two parts, each with Takeout/ inside.
        const auto first = all.mid(0, 10);
        const auto second = all.mid(10);
        QVERIFY(LibraryImportZip::write(dir.filePath(u"takeout-001.zip"_s), first));
        QVERIFY(LibraryImportZip::write(dir.filePath(u"takeout-002.zip"_s), second));
        QFile broken(dir.filePath(u"takeout-003.zip"_s));
        QVERIFY(broken.open(QIODevice::WriteOnly));
        broken.write("PK not really");
        broken.close();
        QStringList problems;
        const auto files = LibraryImportFiles::open({dir.path()}, nullptr, &problems);
        QCOMPARE(problems.size(), 1);
        const auto plan = LibraryImportPlanner::plan(*files, problems);
        checkTakeoutPlan(plan);
        QCOMPARE(plan.skipped.value(int(LibraryImportSkip::UnreadableArchive)), 1);
        // Entries are read in place and unpacked one at a time.
        const auto *item = byName(plan, u"IMG_0002.HEIC"_s);
        QVERIFY(item);
        bool temporary = false;
        const QString path = files->materialize(files->files()[size_t(item->file)], dir.filePath(u"scratch"_s), &temporary);
        QVERIFY(temporary);
        QCOMPARE(QFileInfo(path).fileName(), u"IMG_0002.HEIC"_s);
        QCOMPARE(QFileInfo(path).size(), 102);
        QCOMPARE(files->data(files->files()[size_t(item->file)], 10).size(), 0); // above the limit
    }

    void plansICloudExport()
    {
        QTemporaryDir dir;
        const QByteArray details = "imgName,fileChecksum,favorite,hidden,deleted,originalCreationDate,viewCount,importDate\n"
                                   "IMG_0861.HEIC,abc,yes,no,no,\"Tuesday November 19,2024 8:31 AM GMT\",1,x\n"
                                   "IMG_0861.MOV,abd,no,no,no,\"Tuesday November 19,2024 8:31 AM GMT\",1,x\n"
                                   "IMG_0862.JPG,abe,no,yes,no,\"Tuesday November 19,2024 9:00 AM GMT\",1,x\n"
                                   "IMG_0863.JPG,abf,no,no,yes,\"Tuesday November 19,2024 9:05 AM GMT\",1,x\n"
                                   "IMG_0864.JPG,abg,no,no,no,\"Tuesday November 19,2024 9:10 AM GMT\",1,x\n";
        writeTree(dir.path(), {
                                  {u"iCloud Photos Part 1 of 2/Photos/Photo Details.csv"_s, details},
                                  {u"iCloud Photos Part 1 of 2/Photos/IMG_0861.HEIC"_s, QByteArray(50, 'a')},
                                  {u"iCloud Photos Part 1 of 2/Photos/IMG_0861-1.MOV"_s, QByteArray(51, 'b')},
                                  {u"iCloud Photos Part 1 of 2/Photos/IMG_0862.JPG"_s, QByteArray(52, 'c')},
                                  {u"iCloud Photos Part 1 of 2/Photos/IMG_0863.JPG"_s, QByteArray(53, 'd')},
                                  {u"iCloud Photos Part 1 of 2/Recently Deleted/IMG_0001.JPG"_s, QByteArray(54, 'e')},
                                  {u"iCloud Photos Part 2 of 2/Albums/Summer.csv"_s, "Images\nIMG_0861.HEIC\nIMG_0862.JPG\n"},
                                  {u"iCloud Photos Part 2 of 2/Albums/Favorites.csv"_s, "Images\nIMG_0861.HEIC\n"},
                              });
        const auto plan = LibraryImportPlanner::plan(*LibraryImportFiles::open({dir.path()}));
        QCOMPARE(int(plan.items.size()), 3);
        const auto *live = byName(plan, u"IMG_0861.HEIC"_s);
        QVERIFY(live);
        QVERIFY(live->source == LibraryImportSource::ICloudPhotos);
        QVERIFY(live->metadata.timeSource == LibraryImportMetadata::TimeSource::CaptureMinute);
        QCOMPARE(live->metadata.takenAt.value_or(0), 1732005060.0); // 2024-11-19 08:31 UTC
        QVERIFY(live->metadata.favorite);
        QCOMPARE(live->albums, QStringList{u"Summer"_s});
        // The renamed Live Photo video finds its row.
        QCOMPARE(byName(plan, u"IMG_0861-1.MOV"_s)->metadata.takenAt.value_or(0), 1732005060.0);
        QVERIFY(byName(plan, u"IMG_0862.JPG"_s)->metadata.hidden);
        QCOMPARE(plan.skipped.value(int(LibraryImportSkip::Deleted)), 2);
        QCOMPARE(plan.skipped.value(int(LibraryImportSkip::ListedWithoutFile)), 1); // IMG_0864
        QCOMPARE(plan.albums.size(), 1);
    }

    void readsCsvAndDates()
    {
        const auto rows = LibraryImportICloud::parseCsv(QString::fromUtf8("\xEF\xBB\xBF" "a,\"b,c\",\"d \"\"q\"\"\"\r\n\nx,\"multi\nline\"\n"));
        QCOMPARE(rows.size(), 2);
        QCOMPARE(rows[0], (QStringList{u"a"_s, u"b,c"_s, u"d \"q\""_s}));
        QCOMPARE(rows[1][1], u"multi\nline"_s);
        QCOMPARE(LibraryImportICloud::parseDate(u"Tuesday November 19,2024 8:31 PM GMT"_s), 1732048260.0);
        QCOMPARE(LibraryImportICloud::parseDate(u"November 19, 2024 8:31 AM GMT"_s), 1732005060.0);
        QVERIFY(std::isnan(LibraryImportICloud::parseDate(u"yesterday"_s)));
        QVERIFY(LibraryImportICloud::isPartFolder(u"iCloud Fotos Teil 1 von 37"_s));
        QVERIFY(!LibraryImportICloud::isPartFolder(u"iCloud Photos"_s));
    }

    void mergesAcrossSources()
    {
        LibraryImportItem google;
        google.id = u"g"_s;
        google.name = u"IMG_1.jpg"_s;
        google.size = 10;
        google.source = LibraryImportSource::GooglePhotos;
        google.metadata.takenAt = 1000;
        google.albums = {u"A"_s};
        LibraryImportItem apple = google;
        apple.id = u"a"_s;
        apple.name = u"IMG_1 copy.jpg"_s;
        apple.source = LibraryImportSource::ICloudPhotos;
        apple.metadata.takenAt = 960; // the same minute
        apple.metadata.timeSource = LibraryImportMetadata::TimeSource::CaptureMinute;
        apple.metadata.favorite = true;
        apple.albums = {u"B"_s};
        std::vector<LibraryImportItem> items{apple, google};
        QCOMPARE(LibraryImportPlanner::mergeAcrossSources(items), 1);
        QCOMPARE(int(items.size()), 1);
        // The copy with seconds is kept and gets the other's favourite and albums.
        QCOMPARE(items[0].id, u"g"_s);
        QVERIFY(items[0].metadata.favorite);
        QCOMPARE(items[0].albums, (QStringList{u"A"_s, u"B"_s}));
        QCOMPARE(items[0].alsoIn, 1 << int(LibraryImportSource::ICloudPhotos));
    }

    // MARK: Matching against the server

    void matchesServerPhotos()
    {
        using namespace LibraryImportMatcher;
        LibraryImportItem item;
        item.id = u"x"_s;
        item.name = u"IMG_0001.jpg"_s;
        item.size = 1000;
        auto candidate = [](FileId id, const QString &path, qint64 size, double captured) {
            RemoteCandidate c;
            c.fileId = id;
            c.path = path;
            c.size = size;
            c.capturedAt = captured;
            c.modifiedAt = captured;
            return c;
        };
        // Backup rules: the same second and size.
        auto found = match(item, 5000, false, {candidate(1, u"/Photos/other.jpg"_s, 1000, 5000)});
        QVERIFY(found);
        QVERIFY(found->second == Rule::BackupRules);
        // Same name and size, whatever the time (the server added " (2)").
        found = match(item, 5000, false, {candidate(2, u"/Photos/IMG_0001 (2).JPG"_s, 1000, 99999)});
        QVERIFY(found);
        QVERIFY(found->second == Rule::NameAndSize);
        // Minute times: same minute and size, or whole hours apart with the same name.
        found = match(item, 5040, true, {candidate(3, u"/Photos/a.jpg"_s, 1000, 5059)});
        QVERIFY(found);
        QVERIFY(found->second == Rule::SameMinute);
        found = match(item, 5040, true, {candidate(4, u"/Photos/IMG_0001.HEIC"_s, 5, 5040 + 7200 + 20)});
        QVERIFY(found);
        QVERIFY(!match(item, 5040, true, {candidate(5, u"/Photos/b.jpg"_s, 5, 5040 + 7200)}));
        // Nothing alike.
        QVERIFY(!match(item, 5000, false, {candidate(6, u"/Photos/c.jpg"_s, 999, 7000)}));
        QCOMPARE(stem(u"IMG_1 (3).JPG"_s), u"img_1"_s);
        item.name = u"IMG_0001-edited.jpg"_s;
        QVERIFY(resource(item, 1).rendition == LocalResource::Rendition::Edited);
    }

private:
    void threeUploadsAtATimeNeverTheSameNameTwice()
    {
        // memory-perf: the lanes of the import's uploads (Apple's LibraryImporter: three).
        LibraryImportLanes lanes;
        QCOMPARE(lanes.lanes(), 3);
        QVERIFY(lanes.canStart(u"/Photos/Google Photos/2019"_s, u"IMG_0001.JPG"_s));
        lanes.start(u"/Photos/Google Photos/2019"_s, u"IMG_0001.JPG"_s);
        // The same name into the same folder waits (case does not matter: the server's file names do not).
        QVERIFY(!lanes.canStart(u"/Photos/Google Photos/2019"_s, u"img_0001.jpg"_s));
        // Into another folder it runs.
        QVERIFY(lanes.canStart(u"/Photos/Google Photos/2020"_s, u"IMG_0001.JPG"_s));
        lanes.start(u"/Photos/Google Photos/2020"_s, u"IMG_0001.JPG"_s);
        lanes.start(u"/Photos/Google Photos/2020"_s, u"IMG_0002.JPG"_s);
        QCOMPARE(lanes.running(), 3);
        QVERIFY(lanes.full());
        QVERIFY(!lanes.canStart(u"/Photos/Google Photos/2020"_s, u"IMG_0003.JPG"_s));
        lanes.finish(u"/Photos/Google Photos/2019"_s, u"IMG_0001.JPG"_s);
        QVERIFY(lanes.canStart(u"/Photos/Google Photos/2019"_s, u"img_0001.jpg"_s));
        QCOMPARE(LibraryImportLanes(0).lanes(), 1);
    }

    void checkTakeoutPlan(const LibraryImportPlan &plan)
    {
        QStringList names;
        for (const auto &item : plan.items)
            names.append(item.name);
        names.sort();
        QCOMPARE(names, (QStringList{u"IMG_0001(1).jpg"_s, u"IMG_0001.jpg"_s, u"IMG_0002-edited.HEIC"_s, u"IMG_0002.HEIC"_s,
                                     u"IMG_0002.MP4"_s, u"PXL_20240614_100509123.PORTRAIT.ORIGINAL_with_a_long_tail.jpg"_s,
                                     u"hidden.jpg"_s}));
        const auto *first = byName(plan, u"IMG_0001.jpg"_s);
        QCOMPARE(first->metadata.takenAt.value_or(0), 1718359509.0);
        QCOMPARE(first->metadata.caption, u"Lisbon at noon"_s);
        QVERIFY(first->metadata.favorite);
        QCOMPARE(first->albums, QStringList{u"Lisbon Trip"_s});
        QCOMPARE(byName(plan, u"IMG_0001(1).jpg"_s)->metadata.takenAt.value_or(0), 1718359600.0);
        QCOMPARE(byName(plan, u"IMG_0002-edited.HEIC"_s)->metadata.takenAt.value_or(0), 1718360000.0);
        QVERIFY(byName(plan, u"IMG_0002.MP4"_s)->kind == MediaKind::Video);
        QCOMPARE(byName(plan, u"IMG_0002.MP4"_s)->metadata.takenAt.value_or(0), 1718360000.0);
        QCOMPARE(byName(plan, u"PXL_20240614_100509123.PORTRAIT.ORIGINAL_with_a_long_tail.jpg"_s)->metadata.takenAt.value_or(0),
                 1718361000.0);
        QVERIFY(byName(plan, u"hidden.jpg"_s)->metadata.hidden);
        QCOMPARE(plan.duplicatesInExport, 1);
        QCOMPARE(plan.skipped.value(int(LibraryImportSkip::Deleted)), 2);
        QCOMPARE(plan.skipped.value(int(LibraryImportSkip::UnsupportedType)), 1);
        QCOMPARE(plan.albums.size(), 1);
        QCOMPARE(plan.photoCount(), 6);
        QCOMPARE(plan.videoCount(), 1);
        QVERIFY(!plan.key.isEmpty());
        QCOMPARE(plan.years()->first, 2024);
    }
};

QTEST_GUILESS_MAIN(TestLibraryImport)
#include "test_library_import.moc"
