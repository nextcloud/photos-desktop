// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// delight-a (SPEC-2026-11-27 §8.8, §8.9, Apple §16.8): photo of the day, colour from the photo, rotation, key photos,
// the QR encoder and the phone upload share. Cases ported from photos-apple: PhotosDomainTests/ExtrasTests.swift
// (PhotoOfTheDayTests), LookTests.swift (PhotoPaletteTests), FeelTests.swift (KeyPhotoTests),
// PhotosCoreTests/AmbientTests.swift. QR fixtures (`fixtures/qr/matrix-N.txt`) were made with Core Image's
// CIQRCodeGenerator (level M) on macOS.

#include "domain/AmbientKeyPhoto.h"
#include "domain/AmbientPalette.h"
#include "domain/AmbientRotation.h"
#include "domain/PhoneUploadQr.h"
#include "domain/PhotoOfDay.h"
#include "net/PhoneUploadShare.h"

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTest>

#include <set>

using namespace ncp::domain;
using namespace Qt::StringLiterals;

namespace {

double day(int y, int m, int d)
{
    return double(QDateTime(QDate(y, m, d), QTime(12, 0), QTimeZone::UTC).toSecsSinceEpoch());
}

PhotoOfDayCandidate candidate(qint64 id, double date, bool favorite = false, const QString &name = u"IMG.jpg"_s,
                              const QString &mime = u"image/jpeg"_s, bool people = false)
{
    PhotoOfDayCandidate c;
    c.fileId = id;
    c.timestamp = date;
    c.isFavorite = favorite;
    c.name = name;
    c.mimeType = mime;
    c.hasPeople = people;
    return c;
}

std::vector<PaletteColor> sweep()
{
    std::vector<PaletteColor> colors{PaletteColor::black(), PaletteColor::white(), PaletteColor(0.5, 0.5, 0.5)};
    for (double hue = 0; hue < 1.0; hue += 1.0 / 24) {
        for (double saturation : {0.0, 0.2, 0.6, 1.0}) {
            for (double lightness : {0.05, 0.3, 0.5, 0.7, 0.95})
                colors.push_back(PaletteColor::fromHsl(hue, saturation, lightness));
        }
    }
    return colors;
}

QByteArray fixture(const QString &name)
{
    QFile file(QFINDTESTDATA(u"fixtures/"_s + name));
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}

/// The mask of a reference matrix, read from its format bits next to the top-left finder.
int maskOf(const QStringList &rows)
{
    int bits = 0;
    const auto dark = [&rows](int x, int y) { return rows[y][x] == u'1'; };
    for (int i = 0; i <= 5; ++i)
        bits |= dark(8, i) << i;
    bits |= dark(8, 7) << 6;
    bits |= dark(8, 8) << 7;
    bits |= dark(7, 8) << 8;
    for (int i = 9; i < 15; ++i)
        bits |= dark(14 - i, 8) << i;
    for (int mask = 0; mask < 8; ++mask) {
        if (PhoneUploadQr::formatBits(mask) == bits)
            return mask;
    }
    return -1;
}

} // namespace

class TestAmbient : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    // MARK: Photo of the day

    void prefersThisVeryDayInAnEarlierYear()
    {
        const auto choice = PhotoOfDay::choose(day(2026, 11, 24), {candidate(1, day(2023, 11, 22), true), candidate(2, day(2021, 11, 24))},
                                               {candidate(9, day(2020, 1, 1), true)}, {}, QTimeZone::UTC);
        QVERIFY(choice);
        QCOMPARE(choice->fileId, 2);
        QCOMPARE(choice->reason, PhotoOfDayChoice::Reason::YearsAgo);
        QCOMPARE(choice->years, 5);
    }

    void nearbyDaysWhenTheDayItselfHasNothingGood()
    {
        const auto choice = PhotoOfDay::choose(
            day(2026, 11, 24), {candidate(1, day(2023, 11, 22)), candidate(2, day(2021, 11, 24), false, u"Screenshot 2021-11-24.png"_s)}, {},
            {}, QTimeZone::UTC);
        QVERIFY(choice);
        QCOMPARE(choice->fileId, 1);
        QCOMPARE(choice->reason, PhotoOfDayChoice::Reason::AroundThisDay);
        QCOMPARE(choice->years, 3);
    }

    void yearsAgoAcrossNewYearCountsLikeOnThisDay()
    {
        // 1 January 2026: 30 December 2024 lies around 1 January 2025, one year ago (not 2026 − 2024 = 2); a photo of
        // 30 December 2025 is two days old and no photo of this day at all.
        const auto choice =
            PhotoOfDay::choose(day(2026, 1, 1), {candidate(1, day(2024, 12, 30)), candidate(2, day(2025, 12, 30))}, {},
                               {}, QTimeZone::UTC);
        QVERIFY(choice);
        QCOMPARE(choice->fileId, 1);
        QCOMPARE(choice->reason, PhotoOfDayChoice::Reason::AroundThisDay);
        QCOMPARE(choice->years, 1);
        QVERIFY(!PhotoOfDay::choose(day(2026, 1, 1), {candidate(2, day(2025, 12, 30))}, {}, {}, QTimeZone::UTC));
    }

    void favouritesAndPeopleWinAmongTheSameDay()
    {
        const std::vector<PhotoOfDayCandidate> photos{candidate(1, day(2020, 11, 24)),
                                                      candidate(2, day(2019, 11, 24), false, u"IMG.jpg"_s, u"image/jpeg"_s, true),
                                                      candidate(3, day(2018, 11, 24), true)};
        QCOMPARE(PhotoOfDay::choose(day(2026, 11, 24), photos, {}, {}, QTimeZone::UTC)->fileId, 3);
        const std::vector<PhotoOfDayCandidate> two(photos.begin(), photos.begin() + 2);
        QCOMPARE(PhotoOfDay::choose(day(2026, 11, 24), two, {}, {}, QTimeZone::UTC)->fileId, 2);
    }

    void fallsBackToAFavouriteNotShownLately()
    {
        const std::vector<PhotoOfDayCandidate> favorites{candidate(7, day(2015, 2, 3), true), candidate(8, day(2016, 4, 5), true)};
        const auto choice = PhotoOfDay::choose(day(2026, 11, 24), {}, favorites, {7}, QTimeZone::UTC);
        QVERIFY(choice);
        QCOMPARE(choice->fileId, 8);
        QCOMPARE(choice->reason, PhotoOfDayChoice::Reason::Favorite);
        // Everything was shown lately: a repeat is better than nothing.
        QVERIFY(PhotoOfDay::choose(day(2026, 11, 24), {}, favorites, {7, 8}, QTimeZone::UTC).has_value());
    }

    void screenshotsTinyImagesAndThisYearsPhotosAreNeverChosen()
    {
        auto tiny = candidate(3, day(2020, 11, 24));
        tiny.width = 300;
        tiny.height = 200;
        const std::vector<PhotoOfDayCandidate> photos{candidate(1, day(2020, 11, 24), false, u"Screenshot 2020-11-24 at 10.00.00.jpg"_s),
                                                      candidate(2, day(2020, 11, 24), false, u"IMG.png"_s, u"image/png"_s), tiny,
                                                      candidate(4, day(2026, 11, 24))};
        QVERIFY(!PhotoOfDay::choose(day(2026, 11, 24), photos, {}, {}, QTimeZone::UTC).has_value());
    }

    void theChoiceIsStableForADayAndVariesBetweenDays()
    {
        std::vector<PhotoOfDayCandidate> favorites;
        for (int i = 1; i <= 20; ++i)
            favorites.push_back(candidate(i, day(2015, 1, i), true));
        const auto first = PhotoOfDay::choose(day(2026, 11, 24), {}, favorites, {}, QTimeZone::UTC);
        const auto again = PhotoOfDay::choose(day(2026, 11, 24) + 3600, {}, favorites, {}, QTimeZone::UTC);
        QCOMPARE(first, again);
        std::set<qint64> week;
        for (int i = 1; i <= 7; ++i)
            week.insert(PhotoOfDay::choose(day(2026, 11, 24) + i * 86'400, {}, favorites, {}, QTimeZone::UTC)->fileId);
        QVERIFY(week.size() > 1);
    }

    void dayNumbersAndMixMatchTheAppleApp()
    {
        // 2001-01-01 is day 0; Swift's `&*` / `&+` wrap like unsigned arithmetic.
        QCOMPARE(PhotoOfDay::dayNumber(978'307'200), 0);
        QCOMPARE(PhotoOfDay::dayNumber(978'307'199), -1);
        QCOMPARE(PhotoOfDay::mix(0, 0), 0ULL);
        QVERIFY(PhotoOfDay::mix(9000, 1) != PhotoOfDay::mix(9000, 2));
    }

    // MARK: Colour from the photo

    void luminanceAndContrastFollowWcag()
    {
        QCOMPARE(PaletteColor::white().relativeLuminance(), 1.0);
        QCOMPARE(PaletteColor::black().relativeLuminance(), 0.0);
        QVERIFY(std::abs(PaletteColor::white().contrast(PaletteColor::black()) - 21) < 0.001);
        // #767676 is the classic 4.54:1 grey on white.
        QVERIFY(std::abs(PaletteColor::fromBytes(0x76, 0x76, 0x76).contrast(PaletteColor::white()) - 4.54) < 0.01);
    }

    void hslRoundTrips()
    {
        for (const auto &color : sweep()) {
            const auto hsl = color.hsl();
            const auto back = PaletteColor::fromHsl(hsl.hue, hsl.saturation, hsl.lightness);
            QVERIFY(std::abs(back.red - color.red) < 1e-6 && std::abs(back.green - color.green) < 1e-6 && std::abs(back.blue - color.blue) < 1e-6);
        }
        const auto red = PaletteColor(1, 0, 0).hsl();
        QVERIFY(red.hue == 0 && red.saturation == 1 && red.lightness == 0.5);
    }

    void luminanceTargetIsReachedKeepingTheHue()
    {
        const PaletteColor teal(0.1, 0.6, 0.55);
        const auto dark = teal.withLuminance(0.02);
        QVERIFY(std::abs(dark.relativeLuminance() - 0.02) < 0.001);
        QVERIFY(std::abs(dark.hsl().hue - teal.hsl().hue) < 0.01);
    }

    void colourfulPixelsWinOverGrey()
    {
        // Filled by resize(): GCC 15 reports a false -Warray-bounds for vector::insert(end, n, value) here.
        std::vector<PaletteColor> pixels(48, PaletteColor(0.45, 0.45, 0.47));
        pixels.resize(64, PaletteColor(0.8, 0.1, 0.12));
        const auto dominant = PhotoPalette::dominant(pixels);
        QVERIFY(dominant && dominant->red > 0.7 && dominant->green < 0.2);
    }

    void greyPhotosStayGrey()
    {
        std::vector<PaletteColor> pixels;
        for (int i = 0; i < 64; ++i)
            pixels.emplace_back(i / 64.0, i / 64.0, i / 64.0);
        const auto dominant = PhotoPalette::dominant(pixels);
        QVERIFY(dominant && dominant->hsl().saturation < 0.01);
        QVERIFY(std::abs(dominant->red - 0.49) < 0.05);
        QVERIFY(!PhotoPalette::dominant({}).has_value());
        // A few specks do not colour a grey photo.
        std::vector<PaletteColor> specks(63, PaletteColor(0.5, 0.5, 0.5));
        specks.emplace_back(0.1, 0.2, 0.9);
        QCOMPARE(*PhotoPalette::dominant(specks), PaletteColor(0.5, 0.5, 0.5));
    }

    void everyToneKeepsItsTextReadable()
    {
        for (const auto role : PhotoTint::allRoles) {
            for (const auto &color : sweep())
                QVERIFY2(PhotoTint::tone(role, color).contrast(PhotoTint::text(role)) >= 7, qPrintable(color.name()));
        }
        const PaletteColor orange(0.95, 0.55, 0.1);
        for (const auto role : PhotoTint::allRoles)
            QVERIFY(std::abs(PhotoTint::tone(role, orange).hsl().hue - orange.hsl().hue) < 0.02);
        QVERIFY(PhotoTint::tone(PhotoTintRole::Backdrop, orange).hsl().saturation <= 0.55 + 1e-9);
        QCOMPARE(PhotoTint::roleFromString(u"headerDark"_s), std::optional(PhotoTintRole::HeaderDark));
        QCOMPARE(PaletteColor(1, 0.5, 0).name(), u"#ff8000"_s);
    }

    void mixingIsLinearAndClamped()
    {
        QCOMPARE(PaletteColor::black().mixed(PaletteColor::white(), 0.25), PaletteColor(0.25, 0.25, 0.25));
        QCOMPARE(PaletteColor::black().mixed(PaletteColor::white(), 2), PaletteColor::white());
        QCOMPARE(PaletteColor(2, -1, std::nan("")), PaletteColor(1, 0, 0));
    }

    // MARK: Rotation

    void rotationIsStableAndVisitsEveryPhoto()
    {
        QCOMPARE(AmbientRotation::seed(u"favorites"_s), AmbientRotation::seed(u"favorites"_s));
        QVERIFY(AmbientRotation::seed(u"favorites"_s) != AmbientRotation::seed(u"album:own:Holidays"_s));
        // FNV-1a 64 of "a" (published test vector).
        QCOMPARE(AmbientRotation::seed(u"a"_s), 0xaf63dc4c8601ec8cULL);
        const auto order = AmbientRotation::shuffledOrder(50, 42);
        QCOMPARE(std::set<int>(order.begin(), order.end()).size(), size_t(50));
        QCOMPARE(order, AmbientRotation::shuffledOrder(50, 42));
        QVERIFY(order != AmbientRotation::shuffledOrder(50, 43));
        std::set<int> seen;
        for (qint64 slot = 1000; slot < 1050; ++slot)
            seen.insert(*AmbientRotation::index(slot, 50, 42ULL));
        QCOMPARE(seen.size(), size_t(50));
        QCOMPARE(AmbientRotation::index(7, 5, std::nullopt), std::optional(2));
        QCOMPARE(AmbientRotation::index(-1, 5, std::nullopt), std::optional(4));
        QVERIFY(!AmbientRotation::index(3, 0, std::nullopt));
        QCOMPARE(AmbientRotation::slot(7200, 3600), 2);
        QCOMPARE(AmbientRotation::startOfSlot(3, 3600), 10800.0);
    }

    void orientationsAndScreens()
    {
        using AmbientRotation::Orientation;
        QCOMPARE(AmbientRotation::orientation(4000, 3000), Orientation::Landscape);
        QCOMPARE(AmbientRotation::orientation(3000, 4000), Orientation::Portrait);
        QCOMPARE(AmbientRotation::orientation(1000, 1050), Orientation::Square);
        const std::vector<Orientation> photos{Orientation::Portrait, Orientation::Portrait, Orientation::Landscape};
        QCOMPARE(AmbientRotation::next(0, {0, 1, 2}, photos, Orientation::Landscape), std::optional(2));
        QCOMPARE(AmbientRotation::next(0, {0, 1}, photos, Orientation::Landscape), std::optional(0));
        QVERIFY(!AmbientRotation::next(0, {}, photos, Orientation::Landscape));
    }

    void fillCropCentresTheScreenShape()
    {
        QCOMPARE(AmbientRotation::fillCrop(QSize(4000, 3000), QSize(1920, 1080)), QRect(0, 375, 4000, 2250));
        QCOMPARE(AmbientRotation::fillCrop(QSize(3000, 4000), QSize(1920, 1080)), QRect(0, 1156, 3000, 1688));
        QCOMPARE(AmbientRotation::fillCrop(QSize(4000, 1000), QSize(1000, 1000)), QRect(1500, 0, 1000, 1000));
    }

    // MARK: Key photos

    void favouritesAndGoodPhotosWin()
    {
        using AmbientKeyPhoto::Traits;
        const auto plain = AmbientKeyPhoto::score(Traits{});
        QVERIFY(AmbientKeyPhoto::score(Traits{.isFavorite = true}) > plain);
        QVERIFY(AmbientKeyPhoto::score(Traits{.quality = 0.8f}) > plain);
        QVERIFY(AmbientKeyPhoto::score(Traits{.quality = -0.8f}) < plain);
        QVERIFY(AmbientKeyPhoto::score(Traits{.isUtility = true}) < plain);
        QVERIFY(AmbientKeyPhoto::score(Traits{.isVideo = true}) < plain);
        QVERIFY(AmbientKeyPhoto::score(Traits{.aspectRatio = 3}) < plain);
        QVERIFY(AmbientKeyPhoto::score(Traits{.isPNG = true}) < plain);
        QVERIFY(AmbientKeyPhoto::score(Traits{.isFavorite = true, .hasPreview = false}) < plain);
        QVERIFY(AmbientKeyPhoto::score(Traits{.hasBlurhash = false}) < plain);
        QVERIFY(AmbientKeyPhoto::score(Traits{.isFavorite = true}) > AmbientKeyPhoto::score(Traits{.quality = 1}));
    }

    void bestAndHighlights()
    {
        const std::vector<float> scores{0, 3, 1, 3, -1, 2, 0.5};
        QCOMPARE(AmbientKeyPhoto::best(0, 7, scores), std::optional(1));
        QCOMPARE(AmbientKeyPhoto::best(2, 5, scores), std::optional(3));
        QVERIFY(!AmbientKeyPhoto::best(4, 4, scores));
        QCOMPARE(AmbientKeyPhoto::highlights(0, 7, scores, 3), (std::vector<int>{1, 3, 5}));
        QCOMPARE(AmbientKeyPhoto::highlights(4, 7, scores, 5), (std::vector<int>{5, 4, 6}));
        QCOMPARE(AmbientKeyPhoto::highlights(0, 7, scores, 0), std::vector<int>{});
    }

    void livingCoverStartsWithTheCoverAndSkipsVideos()
    {
        using AmbientKeyPhoto::Traits;
        const QList<qint64> ids{10, 11, 12, 13, 14, 15};
        const std::vector<Traits> traits{Traits{}, Traits{.isFavorite = true}, Traits{.isVideo = true},
                                         Traits{.isFavorite = true, .isVideo = true}, Traits{.isPNG = true}, Traits{}};
        QCOMPARE(AmbientKeyPhoto::livingCover(ids, traits, 15, 3), (QList<qint64>{15, 11, 10}));
        QCOMPARE(AmbientKeyPhoto::livingCover(ids, traits, std::nullopt, 10), (QList<qint64>{11, 10, 14, 15}));
        QCOMPARE(AmbientKeyPhoto::livingCover(ids, traits, 99, 1), (QList<qint64>{11}));
        QVERIFY(AmbientKeyPhoto::livingCover({}, {}, std::nullopt).isEmpty());
    }

    // MARK: QR codes

    void qrCapacitiesOfLevelM()
    {
        const QList<int> expected{14, 26, 42, 62, 84, 106, 122, 152, 180, 213};
        for (int version = 1; version <= 10; ++version)
            QCOMPARE(PhoneUploadQr::capacity(version), expected[version - 1]);
        QVERIFY(PhoneUploadQr::encode(QByteArray(214, 'a')).isNull());
        QCOMPARE(PhoneUploadQr::encode(QByteArray(213, 'a')).version(), 10);
    }

    void qrBuildingBlocks()
    {
        // The format bits of level M (ISO 18004 Annex C table): mask 0 is 101010000010010.
        QCOMPARE(PhoneUploadQr::formatBits(0), 0b101010000010010);
        QCOMPARE(PhoneUploadQr::formatBits(5), 0b100000011001110);
        // Version information of version 7 (Annex D): 000111110010010100.
        QCOMPARE(PhoneUploadQr::versionBits(7), 0b000111110010010100);
        // Reed–Solomon codewords of two published 1-M examples: "01234567" (ISO 18004 Annex I) and "HELLO WORLD".
        QCOMPARE(PhoneUploadQr::reedSolomon(QByteArray::fromHex("10200c566180ec11ec11ec11ec11ec11"), 10).toHex(),
                 QByteArray("a524d4c1ed36c7872c55"));
        QCOMPARE(PhoneUploadQr::reedSolomon(QByteArray::fromHex("205b0b78d172dc4d4340ec11ec11ec11"), 10).toHex(),
                 QByteArray("c4232777ebd7e7e25d17"));
        // Data codewords: byte mode, count, data, terminator and padding.
        QCOMPARE(PhoneUploadQr::dataCodewords("A", 1).toHex(), QByteArray("401410ec11ec11ec11ec11ec11ec11ec"));
    }

    void qrMatchesReferenceCodes_data()
    {
        QTest::addColumn<int>("length");
        for (int length : {10, 20, 30, 50, 70, 90, 110, 140, 170, 200, 213})
            QTest::newRow(qPrintable(QString::number(length))) << length;
    }

    void qrMatchesReferenceCodes()
    {
        QFETCH(int, length);
        const QByteArray message = fixture(u"qr/message-%1.txt"_s.arg(length));
        QCOMPARE(message.size(), length);
        const QStringList rows = QString::fromLatin1(fixture(u"qr/matrix-%1.txt"_s.arg(length))).remove(u'\r').split(u'\n', Qt::SkipEmptyParts);
        const int mask = maskOf(rows);
        QVERIFY(mask >= 0);
        const auto code = PhoneUploadQr::encode(message, mask);
        QCOMPARE(code.size(), int(rows.size()));
        QCOMPARE(code.toText(), rows.join(u'\n') + u'\n');
        // The mask with the lowest penalty is the one chosen automatically.
        const auto chosen = PhoneUploadQr::encode(message);
        for (int other = 0; other < 8; ++other)
            QVERIFY(PhoneUploadQr::encode(message, other).penalty() >= chosen.penalty());
    }

    // MARK: Phone upload share

    void phoneUploadShareParsesTheServersAnswer()
    {
        const auto ocs = QJsonDocument::fromJson(fixture(u"phone-upload-share.json"_s)).object().value(u"ocs").toObject();
        const auto link = ncp::net::PhoneUploadShare::parse(ocs.value(u"data"));
        QCOMPARE(link.id, u"42"_s);
        QCOMPARE(link.token, u"Zx8kQe3pLm9TfRb"_s);
        QCOMPARE(link.url, u"https://cloud.example.org/index.php/s/Zx8kQe3pLm9TfRb"_s);
        QCOMPARE(link.permissions, ncp::net::PhoneUploadShare::createOnly);
        QVERIFY(link.hideDownload);
        QCOMPARE(link.path, u"/Photos/From phone/2026-11-28"_s);
    }

    void phoneUploadListingKeepsFilesOnly()
    {
        const auto resources = ncp::dav::parseMultiStatus(fixture(u"phone-upload-listing.xml"_s));
        QVERIFY(resources);
        const ncp::net::ServerConnection connection(QUrl(u"https://cloud.example.org"_s), u"alice"_s, u"alice"_s, u"x"_s);
        const auto arrivals = ncp::net::PhoneUploadShare::parseListing(*resources, connection, u"/Photos/From phone/2026-11-28/"_s);
        QCOMPARE(arrivals.size(), size_t(2));
        QCOMPARE(arrivals[0].fileId, 2202);
        QCOMPARE(arrivals[0].name, u"IMG_0042.HEIC"_s);
        QCOMPARE(arrivals[0].mimeType, u"image/heic"_s);
        QCOMPARE(arrivals[1].path, u"/Photos/From phone/2026-11-28/beach day.jpg"_s);
        QCOMPARE(ncp::net::PhoneUploadShare::folderFor(u"/Photos/"_s, QDate(2026, 11, 28)), u"/Photos/From phone/2026-11-28"_s);
        QCOMPARE(ncp::net::PhoneUploadShare::folderFor({}, QDate(2026, 1, 2)), u"/Photos/From phone/2026-01-02"_s);
        QCOMPARE(ncp::net::PhoneUploadShare::folderFor(u"/"_s, QDate(2026, 1, 2)), u"/From phone/2026-01-02"_s);
    }
};

QTEST_GUILESS_MAIN(TestAmbient)
#include "test_ambient.moc"
