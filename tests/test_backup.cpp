// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Backup (SPEC §7.17): matcher rules (Apple §7.18.4, cases ported from photos-apple
// PhotosBackupTests/BackupMatcherTests.swift), naming, ledger, sources and exclusions, media info.

#include "backup/BackupLedger.h"
#include "backup/BackupMatcher.h"
#include "backup/BackupNaming.h"
#include "backup/BackupRemote.h"
#include "backup/BackupSettings.h"
#include "backup/LocalFiles.h"
#include "store/AccountStore.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>
#include <QTimeZone>

using namespace ncp;
using namespace ncp::backup;
using namespace Qt::StringLiterals;

namespace {
constexpr double t0 = 1'790'000'000;

LocalResource local(const QString &name, double offset = 0, std::optional<qint64> size = 2'000'000, std::optional<int> w = 4032,
                    std::optional<int> h = 3024, MediaKind kind = MediaKind::Image,
                    LocalResource::Rendition rendition = LocalResource::Rendition::Original)
{
    return LocalResource{name, kind, t0 + offset, name, size, w, h, rendition};
}

LocalResource noSize(const QString &name, double offset = 0)
{
    return local(name, offset, 2'000'000, std::nullopt, std::nullopt);
}

RemoteCandidate remote(const QString &path, std::optional<double> captured = 0, double modified = 999, qint64 size = 1,
                       std::optional<int> w = std::nullopt, std::optional<int> h = std::nullopt, MediaKind kind = MediaKind::Image)
{
    static FileId next = 1;
    return RemoteCandidate{next++, path, kind, size, captured ? std::optional(t0 + *captured) : std::nullopt, t0 + modified, w, h};
}

std::optional<MatchReason> reason(const LocalResource &r, const std::vector<RemoteCandidate> &c, const std::vector<LocalResource> &s)
{
    const auto m = BackupMatcher::match(r, c, s);
    return m ? std::optional(m->reason) : std::nullopt;
}

QString matchedPath(const LocalResource &r, const std::vector<RemoteCandidate> &c, const std::vector<LocalResource> &s)
{
    const auto m = BackupMatcher::match(r, c, s);
    return m ? m->candidate.path : QString();
}
} // namespace

class TestBackup : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    // MARK: Matcher

    void exactCopyBySize()
    {
        const auto r = local(u"IMG_1234.HEIC"_s);
        QVERIFY(reason(r, {remote(u"/Photos/2026/IMG_1234.HEIC"_s, 0, 999, 2'000'000)}, {r}) == MatchReason::ServerTimeSize);
    }

    void probableByNameNumber()
    {
        // Files app: "26-09-21 16-53-20 1234.jpg", JPEG-converted (other size); mtime = capture time.
        const auto r = local(u"IMG_1234.HEIC"_s);
        const auto c = remote(u"/Photos/2026/09/26-09-21 16-53-20 1234.jpg"_s, std::nullopt, 0, 3'100'000);
        QVERIFY(reason(r, {c}, {r}) == MatchReason::ServerTimeName);
        QVERIFY(!reason(r, {remote(u"/Photos/26-09-21 16-53-20 1235.jpg"_s, std::nullopt, 0, 3'100'000)}, {r}));
    }

    void convertedByPixelSizeWhenUnique()
    {
        const auto r = local(u"DSC.HEIC"_s); // no number in the name
        const auto c = remote(u"/Photos/Photo 26-09-21.jpg"_s, 0, 999, 999, 3024, 4032); // rotated still matches
        // Its own reason: a converted copy has other bytes, so it never counts as a verified copy.
        QVERIFY(reason(r, {c}, {r}) == MatchReason::ServerConverted);
        QCOMPARE(toString(MatchReason::ServerConverted), u"serverConverted"_s);
        QVERIFY(matchReasonFromString(u"serverConverted"_s) == MatchReason::ServerConverted);
        // Two candidates of that second: no decision by pixel size.
        const auto d = remote(u"/Photos/Photo 26-09-21 (2).jpg"_s, 0, 999, 998, 4032, 3024);
        QVERIFY(!reason(r, {c, d}, {r}));
    }

    void shiftedExifTimeNeedsTheNumber()
    {
        const auto r = local(u"IMG_2000.JPG"_s);
        QVERIFY(reason(r, {remote(u"/Photos/IMG_2000.JPG"_s, 2 * 3600, 50'000, 5)}, {r}) == MatchReason::ServerTimeName);
        QVERIFY(!reason(r, {remote(u"/Photos/IMG_2001.JPG"_s, 2 * 3600, 50'000, 5)}, {r}));
        // Minutes must be equal: 2 h 1 min is not a shift.
        QVERIFY(!reason(r, {remote(u"/Photos/IMG_2000.JPG"_s, 2 * 3600 + 60, 50'000, 5)}, {r}));
        // At most 14 h.
        QVERIFY(!reason(r, {remote(u"/Photos/IMG_2000.JPG"_s, 15 * 3600, 90'000, 5)}, {r}));
        QVERIFY(reason(r, {remote(u"/Photos/IMG_2000.JPG"_s, -14 * 3600, 90'000, 5)}, {r}) == MatchReason::ServerTimeName);
    }

    void aShiftedTimeNeedsAllNumbers()
    {
        const auto first = noSize(u"PXL_20240501_123045123.jpg"_s);
        QVERIFY(!reason(first, {remote(u"/Photos/PXL_20240501_123045789.jpg"_s, 7200, 999, 1234)}, {first}));
        QVERIFY(reason(first, {remote(u"/Photos/PXL_20240501_123045123.jpg"_s, 7200, 999, 1234)}, {first}) == MatchReason::ServerTimeName);
    }

    void burstsAreNotMergedByTime()
    {
        const auto first = local(u"IMG_0010.HEIC"_s);
        const auto second = local(u"IMG_0011.HEIC"_s, 0.4);
        const auto c = remote(u"/Photos/IMG_0011.jpg"_s, 0, 999, 1234, 4032, 3024);
        QVERIFY(!reason(first, {c}, {first, second}));
        QVERIFY(reason(second, {c}, {first, second}) == MatchReason::ServerTimeName);
    }

    void androidNamesOfTheSameSecond()
    {
        const auto first = noSize(u"PXL_20240501_123045123.jpg"_s);
        const auto second = noSize(u"PXL_20240501_123045789.jpg"_s, 0.6);
        const auto onServer = remote(u"/Photos/2024/05/PXL_20240501_123045789.jpg"_s, 0, 999, 1234);
        QVERIFY(!reason(first, {onServer}, {first, second}));
        QVERIFY(reason(second, {onServer}, {first, second}) == MatchReason::ServerTimeName);
        QVERIFY(!reason(first, {onServer}, {first}));
    }

    void samsungBurstNames()
    {
        const auto first = noSize(u"20240501_123045_001.jpg"_s);
        const auto second = noSize(u"20240501_123045_002.jpg"_s);
        const auto onServer = remote(u"/Photos/20240501_123045_002.jpg"_s, 0, 999, 1234);
        QVERIFY(!reason(first, {onServer}, {first, second}));
        QCOMPARE(matchedPath(second, {onServer}, {first, second}), onServer.path);
        QVERIFY(!reason(first, {onServer}, {first}));
    }

    void uuidNames()
    {
        const auto first = noSize(u"3F2504E0-4F89-11D3-9A0C-0305E82C3301.jpg"_s);
        const auto second = noSize(u"9B1DEB4D-3B7D-4BAD-9BDD-2B0D7B3DCB6D.jpg"_s);
        const auto onServer = remote(u"/Photos/9B1DEB4D-3B7D-4BAD-9BDD-2B0D7B3DCB6D.jpg"_s, 0, 999, 1234);
        QVERIFY(!reason(first, {onServer}, {first, second}));
        QVERIFY(!reason(first, {onServer}, {first}));
        QVERIFY(reason(second, {onServer}, {first, second}) == MatchReason::ServerTimeName);
        const auto converted = remote(u"/Photos/9b1deb4d-3b7d-4bad-9bdd-2b0d7b3dcb6d.jpeg"_s, 0, 999, 1234);
        QVERIFY(reason(second, {converted}, {second}) == MatchReason::ServerTimeName);
    }

    void sameNumbersInOneSecondAreNotDecidedByName()
    {
        const LocalResource first{u"a"_s, MediaKind::Image, t0, u"IMG_1234.HEIC"_s, 2000, std::nullopt, std::nullopt, {}};
        const LocalResource second{u"b"_s, MediaKind::Image, t0 + 0.5, u"IMG_1234.JPG"_s, 3000, std::nullopt, std::nullopt, {}};
        const auto files = remote(u"/Photos/26-09-21 16-53-20 1234.jpg"_s, std::nullopt, 0, 3100);
        QVERIFY(!reason(first, {files}, {first, second}));
        QVERIFY(!reason(second, {files}, {first, second}));
        const auto exact = remote(u"/Photos/IMG_1234.JPG"_s, 0, 999, 3000);
        QVERIFY(reason(second, {exact}, {first, second}) == MatchReason::ServerTimeSize);
        QVERIFY(!reason(first, {exact}, {first, second}));
        const LocalResource edit{u"a"_s, MediaKind::Image, t0, u"IMG_E1234.HEIC"_s, 1000, std::nullopt, std::nullopt,
                                 LocalResource::Rendition::Edited};
        QVERIFY(reason(first, {files}, {first, edit}) == MatchReason::ServerTimeName);
    }

    void sameSizeInOneSecondIsAmbiguous()
    {
        // Two different local files of one second with the same size: the size cannot say which one the server has.
        auto first = local(u"DSC_0001.JPG"_s, 0, 2'000'000);
        auto second = local(u"DSC_0002.JPG"_s, 0.3, 2'000'000);
        first.contentHash = u"aa"_s;
        second.contentHash = u"bb"_s;
        const auto c = remote(u"/Photos/holiday.jpg"_s, 0, 999, 2'000'000);
        QVERIFY(!reason(first, {c}, {first, second}));
        QVERIFY(!reason(second, {c}, {first, second}));
        QVERIFY(reason(first, {c}, {first}) == MatchReason::ServerTimeSize);
        // The same content twice (a copy in two folders) is one photo.
        second.contentHash = u"AA"_s;
        QVERIFY(reason(first, {c}, {first, second}) == MatchReason::ServerTimeSize);
    }

    void oneServerFileIsClaimedOnce()
    {
        // The exact copy takes the server file; another local file whose name would agree does not get it as well.
        auto exact = local(u"DSC.HEIC"_s, 0, 2'000'000);
        auto named = local(u"IMG_1234.HEIC"_s, 0.5, 1'000);
        exact.contentHash = u"aa"_s;
        named.contentHash = u"bb"_s;
        const auto c = remote(u"/Photos/IMG_1234.HEIC"_s, 0, 999, 2'000'000);
        QVERIFY(reason(named, {c}, {exact, named}) == MatchReason::ServerTimeName); // alone: by name
        BackupMatcher::Index index({c}, {exact, named});
        QVERIFY(index.match(exact));
        QVERIFY(!index.match(named));
        // The same file asked again keeps its match; so does another file with the same content.
        QVERIFY(index.match(exact));
        auto copy = exact;
        copy.localIdentifier = u"copy"_s;
        QVERIFY(index.match(copy));

        // Claims shared between the batches of a pass.
        BackupMatcher::Index::Claims claims;
        BackupMatcher::Index first({c}, {exact}, &claims);
        QVERIFY(first.match(exact));
        BackupMatcher::Index second({c}, {named}, &claims);
        QVERIFY(!second.match(named));
        QCOMPARE(claims.size(), 1);
    }

    void differentKindOrTime()
    {
        const auto video = local(u"IMG_3000.MOV"_s, 0, 2'000'000, 4032, 3024, MediaKind::Video);
        QVERIFY(!reason(video, {remote(u"/Photos/IMG_3000.HEIC"_s, 0, 999, 2'000'000)}, {}));
        const auto photo = local(u"IMG_3001.HEIC"_s);
        QVERIFY(!reason(photo, {remote(u"/Photos/IMG_3001.HEIC"_s, 10, 10, 2'000'000)}, {}));
    }

    void renditions()
    {
        const auto edit = local(u"IMG_E1234.HEIC"_s, 0, 1'500'000, 4032, 3024, MediaKind::Image, LocalResource::Rendition::Edited);
        const auto original = remote(u"/Photos/IMG_1234.HEIC"_s, 0, 999, 2'000'000, 4032, 3024);
        QVERIFY(!reason(edit, {original}, {edit}));
        const auto apple = remote(u"/Photos/IMG_E1234.jpg"_s, 0, 999, 777);
        QCOMPARE(matchedPath(edit, {original, apple}, {edit}), apple.path);
        const auto photo = local(u"IMG_1234.HEIC"_s);
        const auto serverEdit = remote(u"/Photos/IMG_E1234.HEIC"_s, 0, 999, 1'500'000, 4032, 3024);
        QVERIFY(!reason(photo, {serverEdit}, {photo}));
        // RAW only matches RAW.
        const auto raw = local(u"IMG_1234.DNG"_s, 0, 25'000'000, 4032, 3024, MediaKind::Image, LocalResource::Rendition::Raw);
        const auto jpeg = remote(u"/Photos/IMG_1234.JPG"_s, 0, 999, 2'000'000, 4032, 3024);
        const auto heic = remote(u"/Photos/26-09-21 16-53-20 1234.heic"_s, 0, 999, 25'000'000);
        QVERIFY(!reason(raw, {jpeg, heic}, {raw}));
        const auto dng = remote(u"/Photos/IMG_1234.dng"_s, 0, 999, 5);
        QCOMPARE(matchedPath(raw, {jpeg, dng}, {raw}), dng.path);
    }

    void exactSizeNeedsAKnownSize()
    {
        const auto c = remote(u"/Photos/holiday.heic"_s, 0, 999, 2'000'000);
        const auto sized = noSize(u"DSC.HEIC"_s);
        QVERIFY(reason(sized, {c}, {sized}) == MatchReason::ServerTimeSize);
        const auto zero = local(u"DSC.HEIC"_s, 0, 0, std::nullopt, std::nullopt);
        QVERIFY(!reason(zero, {remote(u"/Photos/empty.heic"_s, 0, 999, 0)}, {zero}));
    }

    void namesAndNumbers()
    {
        QCOMPARE(BackupMatcher::numbers(u"PXL_20240501_123045123.jpg"_s), QStringList({u"20240501"_s, u"123045123"_s}));
        QVERIFY(BackupMatcher::numbers(u"holiday.mp4"_s).isEmpty());
        QVERIFY(BackupMatcher::namesAgree(u"IMG_1234.HEIC"_s, u"26-09-21 16-53-20 1234.jpg"_s));
        QVERIFY(!BackupMatcher::namesAgree(u"IMG_123.HEIC"_s, u"IMG_1234.HEIC"_s));
        QVERIFY(BackupMatcher::namesAgree(u"IMG_1234 (edited).jpg"_s, u"img_1234.heic"_s));
        QVERIFY(BackupMatcher::containsNumber(u"26-09-21 16-53-20 1234.jpg"_s, u"1234"_s));
        QVERIFY(!BackupMatcher::containsNumber(u"IMG_12345.jpg"_s, u"1234"_s));
        QVERIFY(!BackupMatcher::containsNumber(u"IMG_01234.jpg"_s, u"1234"_s));
        QVERIFY(BackupMatcher::isEditedName(u"IMG_E1234 (2).jpg"_s));
        QVERIFY(BackupMatcher::isEditedName(u"Holiday (Edited).png"_s));
        QVERIFY(!BackupMatcher::isEditedName(u"HOME_E12.jpg"_s));
        QVERIFY(!BackupMatcher::isEditedName(u"edited.jpg"_s));
    }

    void indexWorkGrowsWithTheBatch()
    {
        // 2 000 files a minute apart against 2 000 candidates: each lookup looks only at its own seconds.
        std::vector<LocalResource> locals;
        std::vector<RemoteCandidate> candidates;
        for (int i = 0; i < 2000; ++i) {
            locals.push_back(local(u"IMG_%1.JPG"_s.arg(i, 4, 10, QLatin1Char('0')), i * 60.0, 1000 + i));
            candidates.push_back(remote(u"/Photos/IMG_%1.JPG"_s.arg(i, 4, 10, QLatin1Char('0')), i * 60.0, i * 60.0, 1000 + i));
        }
        BackupMatcher::Index index(candidates, locals);
        int matched = 0;
        for (const auto &l : locals)
            matched += index.match(l) ? 1 : 0;
        QCOMPARE(matched, 2000);
        QVERIFY2(index.examined() < 2000 * 40, qPrintable(QString::number(index.examined())));
    }

    // MARK: Naming

    void subfolders()
    {
        const QTimeZone utc = QTimeZone::UTC;
        const double date = double(QDateTime(QDate(2026, 9, 21), QTime(16, 53, 20), utc).toSecsSinceEpoch());
        QCOMPARE(BackupNaming::folder(u"/Photos/"_s, Subfolders::YearMonth, date, utc), u"/Photos/2026/09"_s);
        QCOMPARE(BackupNaming::folder(u"/Photos"_s, Subfolders::None, date, utc), u"/Photos"_s);
        QCOMPARE(BackupNaming::folder(u"/Photos"_s, Subfolders::Year, date, utc), u"/Photos/2026"_s);
        QCOMPARE(BackupNaming::folder(u"/Camera"_s, Subfolders::YearMonthDay, date, utc), u"/Camera/2026/09/21"_s);
        QCOMPARE(BackupNaming::folder(u""_s, Subfolders::None, date, utc), u"/"_s);
        // Local time decides the day: 23:30 UTC is the next day in UTC+2.
        const double late = double(QDateTime(QDate(2026, 12, 31), QTime(23, 30), utc).toSecsSinceEpoch());
        QCOMPARE(BackupNaming::folder(u"/P"_s, Subfolders::YearMonthDay, late, QTimeZone::fromSecondsAheadOfUtc(7200)), u"/P/2027/01/01"_s);
    }

    void fileNames()
    {
        const QTimeZone utc = QTimeZone::UTC;
        const double date = double(QDateTime(QDate(2026, 9, 21), QTime(16, 53, 20), utc).toSecsSinceEpoch());
        Naming original;
        QCOMPARE(BackupNaming::fileName(u"IMG_1234.HEIC"_s, u"HEIC"_s, false, date, original, 0, utc), u"IMG_1234.heic"_s);
        Naming files{Naming::Style::FilesApp, false, {}};
        QCOMPARE(BackupNaming::fileName(u"IMG_1234.HEIC"_s, u"jpg"_s, false, date, files, 0, utc), u"26-09-21 16-53-20 1234.jpg"_s);
        QCOMPARE(BackupNaming::fileName(u"IMG_E1234.HEIC"_s, u"jpg"_s, false, date, files, 0, utc), u"26-09-21 16-53-20 1234 (edited).jpg"_s);
        QCOMPARE(BackupNaming::fileName(u"holiday.png"_s, u"png"_s, false, date, files, 7, utc), u"26-09-21 16-53-20 0007.png"_s);
        Naming masked{Naming::Style::FilesApp, false, u"YYYY-MM-DD_HH.mm"_s};
        QCOMPARE(BackupNaming::fileName(u"IMG_7.MOV"_s, u"mov"_s, true, date, masked, 0, utc), u"2026-09-21_16.53 7.mov"_s);
        Naming prefixed{Naming::Style::FilesApp, true, {}};
        QCOMPARE(BackupNaming::fileName(u"VID_9.MP4"_s, u"mp4"_s, true, date, prefixed, 0, utc), u"Video 26-09-21 16-53-20 9.mp4"_s);
        QCOMPARE(BackupNaming::conflictName(u"IMG_1.JPG"_s, 2), u"IMG_1 (2).JPG"_s);
        QCOMPARE(BackupNaming::conflictName(u"README"_s, 3), u"README (3)"_s);
    }

    // MARK: Settings

    void settingsRoundTrip()
    {
        BackupSettings s;
        s.enabled = true;
        s.accountId = u"admin http://localhost"_s;
        s.folder = u"/Photos/Backup"_s;
        s.subfolders = Subfolders::Year;
        s.naming = {Naming::Style::FilesApp, true, u"YY"_s};
        s.since = 1'700'000'000;
        s.sources.append({u"folder:1"_s, u"/tmp/a"_s, u"a"_s, true, true, false});
        s.devices.append({u"device:1"_s, u"Card"_s, DeviceChoice::AlwaysImport, u"/Photos/Cards"_s, true});
        QCOMPARE(BackupSettings::fromJson(s.toJson()), s);
        // Missing keys keep their defaults.
        const auto empty = BackupSettings::fromJson({});
        QVERIFY(!empty.enabled);
        QCOMPARE(empty.folder, u"/Photos"_s);
        QVERIFY(empty.pauseOnMetered);
        QVERIFY(!empty.pauseOnBattery);
        QVERIFY(empty.subfolders == Subfolders::YearMonth);
    }

    // MARK: Sources and exclusions

    void mediaTypes()
    {
        // The one classifier of local files (backup, device import, manual uploads).
        const QStringList images{u"jpg"_s,  u"JPEG"_s, u"heic"_s, u"heif"_s, u"dng"_s,  u"cr3"_s, u"nef"_s, u"arw"_s,
                                 u"webp"_s, u"avif"_s, u"png"_s,  u"gif"_s,  u"tiff"_s, u"tif"_s, u"jxl"_s};
        const QStringList videos{u"mp4"_s, u"mov"_s, u"MOV"_s, u"m4v"_s, u"3gp"_s};
        const QStringList others{u"xmp"_s, u"aae"_s, u"txt"_s, u"svg"_s, u"pdf"_s, u"psd"_s};
        for (const auto &ext : images)
            QVERIFY2(LocalFiles::kindOf(u"IMG_1."_s + ext) == MediaKind::Image, qPrintable(ext));
        for (const auto &ext : videos)
            QVERIFY2(LocalFiles::kindOf(u"VID_1."_s + ext) == MediaKind::Video, qPrintable(ext));
        for (const auto &ext : others)
            QVERIFY2(!LocalFiles::kindOf(u"IMG_1."_s + ext), qPrintable(ext));
        QVERIFY(!LocalFiles::kindOf(u"jpg"_s));
        QVERIFY(!LocalFiles::kindOf(u".jpg"_s));
        QVERIFY(LocalFiles::isSidecar(u"IMG_1.XMP"_s));
        QVERIFY(LocalFiles::isSidecar(u"IMG_1.aae"_s));
    }

    void exclusions()
    {
        for (const auto &name : {u"IMG_1.JPG.part"_s, u"x.tmp"_s, u"~$doc.jpg"_s, u".~lock.photo.jpg#"_s, u".DS_Store"_s, u"Thumbs.db"_s,
                                 u"IMG_2.JPG.nextcloud"_s, u".hidden.jpg"_s, u"photo.crdownload"_s})
            QVERIFY2(LocalFiles::isExcludedFileName(name), qPrintable(name));
        QVERIFY(!LocalFiles::isExcludedFileName(u"IMG_1.JPG"_s));
        for (const auto &name : {u".git"_s, u"Catalog Previews.lrdata"_s, u"Photos Library.photoslibrary"_s, u"$RECYCLE.BIN"_s, u"@eaDir"_s})
            QVERIFY2(LocalFiles::isExcludedFolderName(name), qPrintable(name));
        QVERIFY(!LocalFiles::isExcludedFolderName(u"2024"_s));
        QVERIFY(LocalFiles::kindOf(u"a.HEIC"_s) == MediaKind::Image);
        QVERIFY(LocalFiles::kindOf(u"a.dng"_s) == MediaKind::Image);
        QVERIFY(LocalFiles::kindOf(u"a.MOV"_s) == MediaKind::Video);
        QVERIFY(!LocalFiles::kindOf(u"a.pdf"_s));
        QVERIFY(!LocalFiles::kindOf(u"a.xmp"_s));
        QVERIFY(LocalFiles::isSidecar(u"IMG_1.XMP"_s));
        QVERIFY(LocalFiles::isWithin(u"/a/b/c.jpg"_s, u"/a/b"_s));
        QVERIFY(LocalFiles::isWithin(u"/a/b"_s, u"/a/b/"_s));
        QVERIFY(!LocalFiles::isWithin(u"/a/bc/d.jpg"_s, u"/a/b"_s));
    }

    void walkSource()
    {
        QTemporaryDir dir;
        const QString root = dir.path();
        auto write = [&](const QString &relative, const QByteArray &data = "x") {
            QDir().mkpath(QFileInfo(root + u'/' + relative).absolutePath());
            QFile f(root + u'/' + relative);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(data);
        };
        write(u"IMG_1.JPG"_s);
        write(u"IMG_1.xmp"_s);
        write(u"2024/clip.mp4"_s);
        write(u"2024/notes.txt"_s);
        write(u"2024/IMG_2.JPG.part"_s);
        write(u".hidden/IMG_3.JPG"_s);
        write(u"Lightroom/Catalog Previews.lrdata/p.jpg"_s);
        write(u"Synced/IMG_4.JPG"_s);
        write(u"AppData/IMG_5.JPG"_s);
        LocalFiles::WalkOptions options;
        options.sourceId = u"s"_s;
        options.root = root;
        options.excludedRoots = {root + u"/AppData"_s};
        options.syncFolders = {root + u"/Synced"_s};
        auto files = LocalFiles::walk(options);
        QStringList paths;
        for (const auto &f : files)
            paths.append(f.relativePath);
        QCOMPARE(paths, QStringList({u"2024/clip.mp4"_s, u"IMG_1.JPG"_s, u"Synced/IMG_4.JPG"_s}));
        QVERIFY(files[0].kind == MediaKind::Video);
        QCOMPARE(files[1].sidecars.size(), 1);
        QVERIFY(!files[1].syncedByDesktopClient);
        QVERIFY(files[2].syncedByDesktopClient);
        options.videos = false;
        QCOMPARE(LocalFiles::walk(options).size(), size_t(2));
    }

    void desktopClientSyncFolders()
    {
        const auto folders = DesktopClient::syncFolders(QFINDTESTDATA("fixtures/nextcloud.cfg"));
        QCOMPARE(folders, QStringList({u"/home/alice/Nextcloud"_s, u"/home/alice/Work"_s, u"/home/alice/Other"_s}));
        QVERIFY(DesktopClient::syncFolders(u"/does/not/exist.cfg"_s).isEmpty());
        // server-verify: which sync folder a file to upload lies in (manual uploads leave those to the client).
        QCOMPARE(DesktopClient::syncFolderOf(u"/home/alice/Nextcloud/Photos/a.jpg"_s, folders), u"/home/alice/Nextcloud"_s);
        QCOMPARE(DesktopClient::syncFolderOf(u"/home/alice/Work"_s, folders), u"/home/alice/Work"_s);
        QCOMPARE(DesktopClient::syncFolderOf(u"/home/alice/Work/../Other/b.jpg"_s, folders), u"/home/alice/Other"_s);
        QVERIFY(DesktopClient::syncFolderOf(u"/home/alice/Nextcloud2/a.jpg"_s, folders).isEmpty());
        QVERIFY(DesktopClient::syncFolderOf(u"/home/alice/Pictures/a.jpg"_s, folders).isEmpty());
        QVERIFY(DesktopClient::syncFolderOf(u"/home/alice/Pictures/a.jpg"_s, {}).isEmpty());
    }

    void stableCheck()
    {
        QVERIFY(LocalFiles::isStable(100, 110));
        QVERIFY(!LocalFiles::isStable(100, 105));
    }

    void suggestedFoldersExist()
    {
        for (const auto &folder : LocalFiles::suggestedFolders())
            QVERIFY(QFileInfo(folder.path).isDir());
    }

    // MARK: Media info

    void timeFromNames()
    {
        auto at = [](int y, int mo, int d, int h, int mi, int s) {
            return double(QDateTime(QDate(y, mo, d), QTime(h, mi, s), QTimeZone::systemTimeZone()).toSecsSinceEpoch());
        };
        QCOMPARE(MediaInfo::timeFromName(u"IMG_20240501_123045.jpg"_s), at(2024, 5, 1, 12, 30, 45));
        QCOMPARE(MediaInfo::timeFromName(u"PXL_20240501_123045123.jpg"_s), at(2024, 5, 1, 12, 30, 45));
        QCOMPARE(MediaInfo::timeFromName(u"2024-05-01 12.30.45.jpg"_s), at(2024, 5, 1, 12, 30, 45));
        QCOMPARE(MediaInfo::timeFromName(u"Screenshot_2024-05-01-12-30-45.png"_s), at(2024, 5, 1, 12, 30, 45));
        QCOMPARE(MediaInfo::timeFromName(u"24-05-01 12-30-45 1234.jpg"_s), at(2024, 5, 1, 12, 30, 45));
        QCOMPARE(MediaInfo::timeFromName(u"Photo 24-05-01 12-30-45 1234.jpg"_s), at(2024, 5, 1, 12, 30, 45));
        QVERIFY(!MediaInfo::timeFromName(u"IMG_1234.JPG"_s));
        QVERIFY(!MediaInfo::timeFromName(u"20241399_999999.jpg"_s));
    }

    void exifTimes()
    {
        QCOMPARE(MediaInfo::parseExifTime(u"2024:05:01 12:30:45"_s, u"+02:00"_s),
                 double(QDateTime(QDate(2024, 5, 1), QTime(10, 30, 45), QTimeZone::UTC).toSecsSinceEpoch()));
        QCOMPARE(MediaInfo::parseExifTime(u"2024:05:01 12:30:45"_s, u"-0500"_s),
                 double(QDateTime(QDate(2024, 5, 1), QTime(17, 30, 45), QTimeZone::UTC).toSecsSinceEpoch()));
        QVERIFY(!MediaInfo::parseExifTime(u"0000:00:00 00:00:00"_s));
    }

    void quickTimeCreation()
    {
        // ftyp + moov(mvhd v0) with creation time 2024-05-01 10:30:45 UTC.
        QByteArray data;
        auto be32 = [](quint32 v) {
            QByteArray b(4, 0);
            qToBigEndian(v, b.data());
            return b;
        };
        data += be32(16) + "ftypqt  " + be32(0);
        const quint32 created = quint32(QDateTime(QDate(2024, 5, 1), QTime(10, 30, 45), QTimeZone::UTC).toSecsSinceEpoch() + 2082844800LL);
        const QByteArray mvhd = be32(8 + 12) + "mvhd" + QByteArray(4, 0) + be32(created) + be32(created);
        data += be32(8 + quint32(mvhd.size())) + "moov" + mvhd;
        QTemporaryDir dir;
        QFile f(dir.filePath(u"clip.mov"_s));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(data);
        f.close();
        QCOMPARE(MediaInfo::quickTimeCreation(f.fileName()),
                 double(QDateTime(QDate(2024, 5, 1), QTime(10, 30, 45), QTimeZone::UTC).toSecsSinceEpoch()));
        const auto info = MediaInfo::read(f.fileName(), MediaKind::Video, 5);
        QCOMPARE(info.captureSource, u"quicktime"_s);
    }

    void mtimeFallback()
    {
        QTemporaryDir dir;
        QFile f(dir.filePath(u"noexif.jpg"_s));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("not a jpeg");
        f.close();
        const auto info = MediaInfo::read(f.fileName(), MediaKind::Image, 1'700'000'000.7);
        QCOMPARE(info.captureSource, u"mtime"_s);
        QCOMPARE(info.captureTime, 1'700'000'000.0);
    }

    void sha256()
    {
        QTemporaryDir dir;
        QFile f(dir.filePath(u"a.jpg"_s));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("abc");
        f.close();
        QCOMPARE(LocalFiles::sha256(f.fileName()), u"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"_s);
        QVERIFY(LocalFiles::sha256(dir.filePath(u"missing.jpg"_s)).isEmpty());
    }

    // MARK: Ledger

    void ledger()
    {
        QTemporaryDir dir;
        store::AccountStore store(dir.filePath(u"library.sqlite"_s));
        store.migrate();
        BackupLedger ledger(store.db());
        LedgerEntry e;
        e.sourceId = u"folder:a"_s;
        e.relativePath = u"2024/IMG_1.JPG"_s;
        e.size = 100;
        e.mtime = 5;
        e.sha256 = u"aa"_s;
        e.captureTime = 1000;
        e.pixelWidth = 4000;
        e.pixelHeight = 3000;
        ledger.upsert(e);
        auto read = ledger.entry(e.sourceId, e.relativePath);
        QVERIFY(read);
        QVERIFY(read->state == LedgerState::Pending);
        QCOMPARE(read->pixelWidth, 4000);
        QCOMPARE(read->resource().originalName, u"IMG_1.JPG"_s);
        QCOMPARE(read->resource().byteSize, 100);
        QVERIFY(!ledger.doneBySha(u"aa"_s));

        e.state = LedgerState::Uploaded;
        e.serverPath = u"/Photos/2024/IMG_1.JPG"_s;
        e.serverFileId = 42;
        ledger.upsert(e);
        // A renamed copy is found by its content.
        const auto done = ledger.doneBySha(u"aa"_s);
        QVERIFY(done);
        QCOMPARE(done->serverFileId, 42);
        QCOMPARE(ledger.byServerFileId(42)->relativePath, e.relativePath);
        // A newer row with that content matched by name and size only does not hide the upload.
        LedgerEntry sized = e;
        sized.sourceId = u"folder:b"_s;
        sized.state = LedgerState::Matched;
        sized.matchedBy = MatchReason::ServerDestination;
        sized.serverFileId = 43;
        sized.updatedAt = 99;
        ledger.upsert(sized);
        QCOMPARE(ledger.doneBySha(u"aa"_s)->serverFileId, 42);
        ledger.remove(sized.sourceId, sized.relativePath);

        LedgerEntry other = e;
        other.relativePath = u"IMG_2.JPG"_s;
        other.state = LedgerState::Skipped;
        other.lastError = SkipReason::onlineOnly;
        other.sha256.clear();
        ledger.upsert(other);
        LedgerEntry synced = other;
        synced.relativePath = u"IMG_3.JPG"_s;
        synced.state = LedgerState::Matched;
        synced.matchedBy = MatchReason::DesktopClient;
        synced.lastError.clear();
        ledger.upsert(synced);
        LedgerEntry failed = other;
        failed.relativePath = u"IMG_4.JPG"_s;
        failed.state = LedgerState::Failed;
        failed.lastError = u"boom"_s;
        failed.attempts = 2;
        ledger.upsert(failed);

        auto counts = ledger.counts({u"folder:a"_s});
        QCOMPARE(counts.uploaded, 1);
        QCOMPARE(counts.skipped, 1);
        QCOMPARE(counts.onlineOnly, 1);
        QCOMPARE(counts.matched, 1);
        QCOMPARE(counts.desktopClient, 1);
        QCOMPARE(counts.failed, 1);
        QCOMPARE(ledger.list(LedgerState::Skipped, 10, {}, SkipReason::onlineOnly).size(), size_t(1));
        QCOMPARE(ledger.list(LedgerState::Matched, 10, {}, toString(MatchReason::DesktopClient)).size(), size_t(1));
        QCOMPARE(ledger.counts({u"folder:other"_s}).uploaded, 0);

        // Gone files: not-done rows go, done rows stay.
        QCOMPARE(ledger.removeMissing(u"folder:a"_s, {}), 2);
        counts = ledger.counts();
        QCOMPARE(counts.uploaded, 1);
        QCOMPARE(counts.matched, 1);
        QCOMPARE(counts.failed, 0);
    }

    // MARK: Uploader and remote helpers

    void candidateSearchBody()
    {
        const net::ServerConnection connection(QUrl(u"https://cloud.example.com"_s), u"alice"_s, u"alice"_s, u"x"_s);
        const auto body = QString::fromUtf8(BackupRemote::candidateSearch(connection, {u"image/jpeg"_s}, 1000, 2000).body());
        QVERIFY(body.contains(u"/files/alice"_s));
        QVERIFY(body.contains(u"<d:limit><d:nresults>20000</d:nresults></d:limit>"_s) || body.contains(u"20000"_s));
        QVERIFY(body.contains(u"metadata-photos-original_date_time"_s));
        // 14 h around the capture times.
        QVERIFY(body.contains(QString::number(1000 - 14 * 3600)));
        QVERIFY(body.contains(QString::number(2000 + 14 * 3600)));
    }
};

QTEST_GUILESS_MAIN(TestBackup)
#include "test_backup.moc"
