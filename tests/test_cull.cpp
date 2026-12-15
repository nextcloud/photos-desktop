// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// photographer: culling marks and keys, the loupe's analysis and geometry, similar-photo fingerprints and grouping,
// Insights' EXIF parsing, scales and summary. Cases ported from photos-apple: Tests/PhotosModelTests/CullingTests.swift,
// Tests/PhotosDomainTests/PhotographerTests.swift; the fingerprint thresholds are checked on synthetic scenes here.

#include "domain/CullLoupe.h"
#include "domain/Culling.h"
#include "domain/Insights.h"
#include "domain/Similar.h"

#include <QLocale>
#include <QTest>

#include <cmath>
#include <random>

using namespace ncp;
using namespace ncp::domain;
using namespace Qt::StringLiterals;

namespace {

/// Left half black, right half white: one hard edge in the middle.
CullPixels edge(int width = 32, int height = 16)
{
    QByteArray bytes(width * height * 4, '\xff');
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width / 2; ++x) {
            const int i = (y * width + x) * 4;
            bytes[i] = bytes[i + 1] = bytes[i + 2] = 0;
        }
    return CullPixels(width, height, bytes);
}

/// A soft ramp from dark to light: no edge anywhere.
CullPixels ramp(int width = 64, int height = 16)
{
    QByteArray bytes(width * height * 4, '\xff');
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) {
            const int i = (y * width + x) * 4;
            bytes[i] = bytes[i + 1] = bytes[i + 2] = char(40 + x * 2);
        }
    return CullPixels(width, height, bytes);
}

/// A made-up photo: a two-colour gradient with a few coloured shapes, described in fractions of the frame so it can
/// be rendered shifted, zoomed (a crop), brighter or with noise.
struct Scene
{
    struct Shape
    {
        double cx, cy, rx, ry;
        int r, g, b;
        bool ellipse;
    };
    int r0, g0, b0, r1, g1, b1;
    double angle;
    std::vector<Shape> shapes;

    explicit Scene(unsigned seed)
    {
        std::mt19937 random(seed);
        auto channel = [&] { return int(random() % 256); };
        auto unit = [&] { return double(random() % 10000) / 10000.0; };
        r0 = channel(), g0 = channel(), b0 = channel(), r1 = channel(), g1 = channel(), b1 = channel();
        angle = unit() * 6.283;
        const int count = 4 + int(random() % 5);
        for (int i = 0; i < count; ++i)
            shapes.push_back({unit(), unit(), 0.05 + unit() * 0.25, 0.05 + unit() * 0.25, channel(), channel(), channel(), random() % 2 == 0});
    }

    /// `zoom` < 1 shows a part of the scene (a crop), `dx`/`dy` shift it, `brightness` adds to every channel.
    CullPixels render(int width = 256, int height = 192, double zoom = 1, double dx = 0, double dy = 0, int brightness = 0,
                      int noise = 0, unsigned noiseSeed = 7) const
    {
        std::mt19937 random(noiseSeed);
        QByteArray bytes(width * height * 4, '\xff');
        const double ca = std::cos(angle), sa = std::sin(angle);
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x) {
                const double u = 0.5 + (double(x) / width - 0.5) * zoom + dx;
                const double v = 0.5 + (double(y) / height - 0.5) * zoom + dy;
                const double t = std::clamp(0.5 + ((u - 0.5) * ca + (v - 0.5) * sa), 0.0, 1.0);
                int r = int(r0 + (r1 - r0) * t), g = int(g0 + (g1 - g0) * t), b = int(b0 + (b1 - b0) * t);
                for (const auto &s : shapes) {
                    const double nx = (u - s.cx) / s.rx, ny = (v - s.cy) / s.ry;
                    const bool inside = s.ellipse ? nx * nx + ny * ny <= 1 : std::abs(nx) <= 1 && std::abs(ny) <= 1;
                    if (inside)
                        r = s.r, g = s.g, b = s.b;
                }
                auto finish = [&](int value) {
                    if (noise > 0)
                        value += int(random() % unsigned(2 * noise + 1)) - noise;
                    return char(std::clamp(value + brightness, 0, 255));
                };
                const int i = (y * width + x) * 4;
                bytes[i] = finish(r);
                bytes[i + 1] = finish(g);
                bytes[i + 2] = finish(b);
            }
        return CullPixels(width, height, bytes);
    }
};

SimilarShots::Photo photo(FileId id, double date, const SimilarPrint &print, const QString &name = {}, qint64 size = 1000,
                          bool favorite = false)
{
    SimilarShots::Photo p;
    p.id = id;
    p.date = date;
    p.print = print;
    p.size = size + id; // distinct sizes: not copies of each other
    p.name = name.isEmpty() ? u"IMG_%1.jpg"_s.arg(id) : name;
    p.directory = u"/Photos"_s;
    p.isFavorite = favorite;
    return p;
}

const QHash<QString, QString> nikon{
    {u"Make"_s, u"NIKON CORPORATION"_s}, {u"Model"_s, u"NIKON D700"_s},     {u"ExposureTime"_s, u"1/1000"_s},
    {u"FNumber"_s, u"2/1"_s},           {u"ISOSpeedRatings"_s, u"125"_s}, {u"DateTimeOriginal"_s, u"2011:03:05 05:38:14"_s},
    {u"FocalLength"_s, u"350/10"_s},
};

} // namespace

class TestCull : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    // The numbers in exposure lines and chart labels follow the user's locale: pinned, so "ƒ/2.8" is what is expected
    // on a German machine too.
    void init() { QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates)); }

    // MARK: Culling

    void tagNamesHaveTheirMeaning()
    {
        QCOMPARE(CullTags::ratingNames(), QStringList({u"★"_s, u"★★"_s, u"★★★"_s, u"★★★★"_s, u"★★★★★"_s}));
        QCOMPARE(CullTags::allNames().size(), 7);
        QVERIFY(CullTags::meaning(u"★★★"_s) == CullTags::Meaning::rating(3));
        QVERIFY(CullTags::meaning(u" ★★ "_s) == CullTags::Meaning::rating(2));
        QVERIFY(CullTags::meaning(u"Pick"_s) == CullTags::Meaning::ofFlag(CullFlag::Pick));
        QVERIFY(CullTags::meaning(u"pick"_s) == CullTags::Meaning::ofFlag(CullFlag::Pick));
        QVERIFY(CullTags::meaning(u"REJECTED"_s) == CullTags::Meaning::ofFlag(CullFlag::Reject));
        QVERIFY(!CullTags::meaning(u"★★★★★★"_s));
        QVERIFY(!CullTags::meaning(u"Picks"_s));
        QVERIFY(!CullTags::meaning(QString()));
        QCOMPARE(CullTags::name(CullTags::Meaning::rating(4)).value(), u"★★★★"_s);
        QVERIFY(!CullTags::name(CullTags::Meaning::ofFlag(CullFlag::None)));
    }

    void markOfTagsHighestRatingAndPickWin()
    {
        QVERIFY(CullTags::mark({u"Dog"_s, u"★★"_s, u"Rejected"_s}) == CullMark(2, CullFlag::Reject));
        QCOMPARE(CullTags::mark({u"★★★★"_s, u"★"_s}).rating, 4);
        QVERIFY(CullTags::mark({u"Rejected"_s, u"Pick"_s}).flag == CullFlag::Pick);
        QVERIFY(CullTags::mark({u"Holiday"_s}).isEmpty());
    }

    void changesTouchOnlyWhatDiffers()
    {
        const CullMark target(3, CullFlag::Pick);
        auto change = CullTags::changes({u"★"_s, u"Pick"_s}, target);
        QCOMPARE(change.remove, QSet<QString>{u"★"_s});
        QVERIFY(change.add == QSet<CullTags::Meaning>{CullTags::Meaning::rating(3)});
        change = CullTags::changes({u"★★★"_s, u"pick"_s}, target);
        QVERIFY(change.remove.isEmpty() && change.add.isEmpty());
        change = CullTags::changes({u"★★"_s, u"★★★★"_s, u"Rejected"_s, u"rejected"_s}, CullMark());
        QCOMPARE(change.remove, (QSet<QString>{u"★★"_s, u"★★★★"_s, u"Rejected"_s, u"rejected"_s}));
        QVERIFY(change.add.isEmpty());
        change = CullTags::changes({u"Pick"_s, u"PICK"_s}, CullMark(0, CullFlag::Pick));
        QVERIFY(change.remove.size() == 1 && change.add.isEmpty());
    }

    void keysAndCommands()
    {
        QVERIFY(CullCommand::fromKey(u'p') == CullCommand::ofFlag(CullFlag::Pick));
        QVERIFY(CullCommand::fromKey(u'X') == CullCommand::ofFlag(CullFlag::Reject));
        QVERIFY(CullCommand::fromKey(u'u') == CullCommand::ofFlag(CullFlag::None));
        QVERIFY(CullCommand::fromKey(u'0') == CullCommand::rate(0));
        QVERIFY(CullCommand::fromKey(u'5') == CullCommand::rate(5));
        QVERIFY(!CullCommand::fromKey(u'6'));
        QVERIFY(!CullCommand::fromKey(u'c'));
        const CullMark mark(2, CullFlag::Reject);
        QVERIFY(CullCommand::rate(4).applied(mark) == CullMark(4, CullFlag::Reject));
        QVERIFY(CullCommand::ofFlag(CullFlag::None).applied(mark) == CullMark(2));
        QCOMPARE(CullMark(9).rating, 5);
    }

    void filtersMatchMarks()
    {
        const CullMark picked(4, CullFlag::Pick), rejected(1, CullFlag::Reject), plain;
        using K = CullFilter::Kind;
        QVERIFY(CullFilter{K::Picks}.matches(picked) && !CullFilter{K::Picks}.matches(rejected));
        QVERIFY(CullFilter{K::Rejected}.matches(rejected) && !CullFilter{K::Rejected}.matches(plain));
        QVERIFY(CullFilter{K::Unflagged}.matches(plain) && !CullFilter{K::Unflagged}.matches(picked));
        QVERIFY(CullFilter{K::NotRejected}.matches(picked) && !CullFilter{K::NotRejected}.matches(rejected));
        QVERIFY((CullFilter{K::Rating, 3}.matches(picked)) && !(CullFilter{K::Rating, 3}.matches(rejected)));
        QVERIFY(CullFilter{K::Unrated}.matches(plain) && !CullFilter{K::Unrated}.matches(rejected));
        QVERIFY(CullFilter{}.matches(rejected));
        for (const auto &text : {u"all"_s, u"picks"_s, u"rejected"_s, u"unflagged"_s, u"notRejected"_s, u"rating:3"_s, u"unrated"_s})
            QCOMPARE(CullFilter::fromString(text).toString(), text);
        QCOMPARE(CullFilter::fromString(u"rating:9"_s).stars, 5);
        QVERIFY(CullFilter::fromString(u"nonsense"_s).kind == K::All);
    }

    void advanceAndWindow()
    {
        QCOMPARE(cullAdvanced(3, 10), 4);
        QCOMPARE(cullAdvanced(9, 10), 9);
        QCOMPARE(cullAdvanced(0, 0), 0);
        QCOMPARE(cullWindow(5, 10, 2), std::make_pair(3, 8));
        QCOMPARE(cullWindow(0, 10, 2), std::make_pair(0, 3));
        QCOMPARE(cullWindow(9, 10, 2), std::make_pair(7, 10));
    }

    // MARK: Loupe

    void histogramCountsEveryPixel()
    {
        const auto histogram = CullLoupe::histogram(edge());
        QCOMPARE(histogram.luminance[0], 256);
        QCOMPARE(histogram.luminance[255], 256);
        const auto grey = CullLoupe::histogram(CullPixels::filled(4, 4, 100, 150, 200));
        QCOMPARE(grey.red[100], 16);
        QCOMPARE(grey.blue[200], 16);
        QCOMPARE(int(std::find_if(grey.luminance.begin(), grey.luminance.end(), [](int c) { return c > 0; }) - grey.luminance.begin()),
                 CullLoupe::luma(100, 150, 200));
        QCOMPARE(CullHistogram().scale(), 1);
    }

    void clippingMarksBlownHighlightsAndBlockedShadows()
    {
        const auto overlay = CullLoupe::clipping(edge());
        QCOMPARE(overlay.coverage, 1.0);
        QCOMPARE(quint8(overlay.pixels.bytes[1]), quint8(90));
        const int white = (0 * 32 + 20) * 4;
        QCOMPARE(quint8(overlay.pixels.bytes[white]), quint8(255));
        QCOMPARE(quint8(overlay.pixels.bytes[white + 1]), quint8(0));
        QCOMPARE(CullLoupe::clipping(CullPixels::filled(4, 4, 120, 120, 120)).coverage, 0.0);
        QCOMPARE(CullLoupe::clipping(CullPixels::filled(2, 2, 255, 30, 30)).coverage, 1.0);
    }

    void peakingMarksTheSharpEdgeOnly()
    {
        const auto overlay = CullLoupe::focusPeaking(edge(), 1, 2, 3);
        QVERIFY(overlay.coverage > 0);
        for (int y = 1; y < 15; ++y) {
            QCOMPARE(quint8(overlay.pixels.bytes[(y * 32 + 15) * 4 + 3]), quint8(255));
            QCOMPARE(quint8(overlay.pixels.bytes[(y * 32 + 16) * 4 + 3]), quint8(255));
            QCOMPARE(quint8(overlay.pixels.bytes[(y * 32 + 4) * 4 + 3]), quint8(0));
            QCOMPARE(quint8(overlay.pixels.bytes[(y * 32 + 28) * 4 + 3]), quint8(0));
        }
        QCOMPARE(quint8(overlay.pixels.bytes[(32 + 15) * 4]), quint8(1));
        QCOMPARE(CullLoupe::focusPeaking(ramp()).coverage, 0.0);
        QCOMPARE(CullLoupe::focusPeaking(CullPixels::filled(2, 2, 0, 0, 0)).coverage, 0.0);
    }

    void peakingKeepsToTheSharpestShare()
    {
        std::mt19937 random(42);
        QByteArray bytes(64 * 64 * 4, '\xff');
        for (int i = 0; i < bytes.size(); i += 4)
            bytes[i] = bytes[i + 1] = bytes[i + 2] = char(random() % 256);
        const auto overlay = CullLoupe::focusPeaking(CullPixels(64, 64, bytes));
        QVERIFY(overlay.coverage > 0);
        QVERIFY(overlay.coverage <= CullLoupe::peakingShare + 0.02);
    }

    void sharpnessAndExposureHints()
    {
        const Scene scene(11);
        const auto sharp = CullLoupe::hints(scene.render(512, 384));
        // A blurred copy: every pixel the mean of its 5 × 5 neighbourhood.
        const auto source = scene.render(512, 384);
        QByteArray blurred(source.bytes.size(), '\xff');
        for (int y = 0; y < 384; ++y)
            for (int x = 0; x < 512; ++x)
                for (int c = 0; c < 3; ++c) {
                    int sum = 0, n = 0;
                    for (int dy = -2; dy <= 2; ++dy)
                        for (int dx = -2; dx <= 2; ++dx) {
                            const int xx = std::clamp(x + dx, 0, 511), yy = std::clamp(y + dy, 0, 383);
                            sum += quint8(source.bytes[(yy * 512 + xx) * 4 + c]);
                            ++n;
                        }
                    blurred[(y * 512 + x) * 4 + c] = char(sum / n);
                }
        const auto soft = CullLoupe::hints(CullPixels(512, 384, blurred));
        QVERIFY2(sharp.sharpness > soft.sharpness * 3, qPrintable(u"%1 vs %2"_s.arg(sharp.sharpness).arg(soft.sharpness)));
        QVERIFY(CullLoupe::hints(ramp()).focus() == CullHints::Focus::Soft);
        const auto white = CullLoupe::hints(CullPixels::filled(8, 8, 255, 255, 255));
        QCOMPARE(white.clippedHighlights, 1.0);
        QVERIFY(white.exposure() == CullHints::Exposure::HighlightsClipped);
        QVERIFY(CullLoupe::hints(CullPixels::filled(8, 8, 20, 20, 20)).exposure() == CullHints::Exposure::Dark);
        QVERIFY(CullLoupe::hints(CullPixels::filled(8, 8, 120, 120, 120)).exposure() == CullHints::Exposure::Fine);
        QCOMPARE(CullHints().focus(), CullHints::Focus::Unknown);
    }

    void loupeGeometry()
    {
        // A 6000 × 4000 photo in a 1500 × 1000 area on a 2× screen: fit is 0.25, 100 % is 2× fit.
        QCOMPARE(CullGeometry::actualPixelsZoom({6000, 4000}, {1500, 1000}, 2), 2.0);
        QCOMPARE(CullGeometry::actualPixelsZoom({400, 300}, {1500, 1000}, 2), 1.0);
        // The loupe always zooms in at least twice.
        QCOMPARE(CullGeometry::loupeZoom({400, 300}, {1500, 1000}, 2), 2.0);
        QCOMPARE(CullGeometry::loupeZoom({6000, 4000}, {1500, 1000}, 1), 4.0);
        const QSizeF pixels(1000, 1000), area(300, 100);
        QCOMPARE(CullGeometry::photoPoint({150, 50}, pixels, area), QPointF(0.5, 0.5));
        QCOMPARE(CullGeometry::photoPoint({100, 0}, pixels, area), QPointF(0, 0));
        QCOMPARE(CullGeometry::photoPoint({0, 100}, pixels, area), QPointF(0, 1));
        QCOMPARE(CullGeometry::photoPoint({175, 75}, pixels, area), QPointF(0.75, 0.75));
        QCOMPARE(CullGeometry::clampedCenter({0, 1}, {400, 400}, {100, 100}), QPointF(0.125, 0.875));
        QCOMPARE(CullGeometry::clampedCenter({0.2, 0.2}, {50, 400}, {100, 100}), QPointF(0.5, 0.2));
    }

    // MARK: Similar photos

    void hashesOfOnePictureAreEqual()
    {
        const auto image = Scene(3).render();
        const auto a = Similarity::print(image);
        QCOMPARE(a, Similarity::print(image));
        QCOMPARE(Similarity::score(a, a), 1.0);
        QCOMPARE(Similarity::hamming(0, ~quint64(0)), 64);
        QCOMPARE(Similarity::hamming(0b1011, 0b0001), 2);
        // The stored form of the histogram round-trips.
        QCOMPARE(SimilarPrint::histogramFromBytes(a.histogramBytes()), a.histogram);
        quint32 sum = 0;
        for (const auto bin : a.histogram)
            sum += bin;
        QVERIFY(std::abs(int(sum) - 65535) < 64);
    }

    void variantsOfOneShotAreASeries()
    {
        // Retakes and edits of one picture: a small shift, brighter, noisy, a smaller copy reach the series threshold; a
        // strong crop is still similar (Apple: strong crops of one photo above 0.74 with a "similar" threshold of 0.62).
        for (unsigned seed = 1; seed <= 20; ++seed) {
            const Scene scene(seed);
            const auto base = Similarity::print(scene.render());
            const double crop = Similarity::score(base, Similarity::print(scene.render(256, 192, 0.85)));
            QVERIFY2(crop >= Similarity::similarThreshold, qPrintable(u"seed %1 crop: %2"_s.arg(seed).arg(crop)));
            const std::vector<std::pair<const char *, CullPixels>> variants{
                {"shift", scene.render(256, 192, 1, 0.03, -0.02)},
                {"brighter", scene.render(256, 192, 1, 0, 0, 14)},
                {"noise", scene.render(256, 192, 1, 0, 0, 0, 8)},
                {"smaller", scene.render(128, 96)},
            };
            for (const auto &[name, image] : variants) {
                const double s = Similarity::score(base, Similarity::print(image));
                QVERIFY2(s >= Similarity::seriesThreshold, qPrintable(u"seed %1 %2: %3"_s.arg(seed).arg(QLatin1StringView(name)).arg(s)));
            }
        }
    }

    void unrelatedPhotosStayBelowTheThreshold()
    {
        // Apple's calibration rule: 99 % of unrelated pairs below the "similar" threshold.
        std::vector<SimilarPrint> prints;
        for (unsigned seed = 100; seed < 160; ++seed)
            prints.push_back(Similarity::print(Scene(seed).render()));
        int pairs = 0, above = 0;
        double highest = 0;
        for (size_t i = 0; i < prints.size(); ++i)
            for (size_t j = i + 1; j < prints.size(); ++j) {
                const double s = Similarity::score(prints[i], prints[j]);
                highest = std::max(highest, s);
                ++pairs;
                if (s >= Similarity::similarThreshold)
                    ++above;
            }
        QVERIFY2(above <= pairs / 100, qPrintable(u"%1 of %2 above, highest %3"_s.arg(above).arg(pairs).arg(highest)));
    }

    void nearestIsSortedAndLimited()
    {
        const Scene scene(5);
        const auto source = Similarity::print(scene.render());
        std::vector<std::pair<FileId, SimilarPrint>> candidates{
            {1, source},
            {2, Similarity::print(scene.render(256, 192, 1, 0, 0, 0, 10))},
            {3, Similarity::print(scene.render(256, 192, 1, 0.02, 0.02))},
            {4, Similarity::print(Scene(77).render())},
        };
        const auto matches = Similarity::nearest(source, candidates, 1);
        QVERIFY(matches.size() >= 2);
        QVERIFY(std::none_of(matches.begin(), matches.end(), [](const auto &m) { return m.id == 1 || m.id == 4; }));
        QVERIFY(matches[0].score >= matches[1].score);
        QCOMPARE(Similarity::nearest(source, candidates, 1, 0, 1).size(), size_t(1));
    }

    void seriesNeedTimeAndLikeness()
    {
        const Scene a(21), b(22);
        const auto pa = Similarity::print(a.render());
        const auto pa2 = Similarity::print(a.render(256, 192, 1, 0.02, 0));
        const auto pa3 = Similarity::print(a.render(256, 192, 0.9));
        const auto pb = Similarity::print(b.render());
        // Three shots of a within a minute, then b, then a again an hour later.
        auto groups = SimilarShots::groups({photo(1, 1000, pa), photo(2, 1020, pa2), photo(3, 1050, pa3), photo(4, 1100, pb),
                                            photo(5, 5000, pa), photo(6, 9000, pb)});
        QCOMPARE(groups.size(), size_t(1));
        QCOMPARE(groups[0].ids, (QList<FileId>{1, 2, 3}));
        QCOMPARE(groups[0].shots.size(), 3);
        QCOMPARE(groups[0].others.size() + groups[0].kept.size(), 3);
        // More than 10 minutes between two shots ends a series.
        groups = SimilarShots::groups({photo(1, 0, pa), photo(2, 601, pa2)});
        QVERIFY(groups.empty());
        groups = SimilarShots::groups({photo(1, 0, pa), photo(2, 600, pa2)});
        QCOMPARE(groups.size(), size_t(1));
    }

    void bestShotIsTheFavouriteElseTheSharpest()
    {
        const Scene a(31);
        auto p1 = Similarity::print(a.render());
        auto p2 = Similarity::print(a.render(256, 192, 1, 0.01, 0));
        auto p3 = Similarity::print(a.render(256, 192, 1, 0, 0.01));
        p1.sharpness = 10;
        p2.sharpness = 90;
        p3.sharpness = 40;
        auto groups = SimilarShots::groups({photo(1, 0, p1), photo(2, 1, p2), photo(3, 2, p3)});
        QCOMPARE(groups.size(), size_t(1));
        QCOMPARE(groups[0].best, FileId(2));
        QVERIFY(groups[0].reason == SimilarShots::Group::Reason::Sharpest);
        QCOMPARE(groups[0].others, (QList<FileId>{1, 3}));
        groups = SimilarShots::groups({photo(1, 0, p1), photo(2, 1, p2), photo(3, 2, p3, {}, 1000, true)});
        QCOMPARE(groups[0].best, FileId(3));
        QVERIFY(groups[0].reason == SimilarShots::Group::Reason::Favorite);
        // Nothing analysed for sharpness: the middle one.
        p1.sharpness = p2.sharpness = p3.sharpness = 0;
        groups = SimilarShots::groups({photo(1, 0, p1), photo(2, 1, p2), photo(3, 2, p3)});
        QCOMPARE(groups[0].best, FileId(2));
        QVERIFY(groups[0].reason == SimilarShots::Group::Reason::Middle);
    }

    void copiesOfOneShotStayTogether()
    {
        const Scene a(41);
        const auto pa = Similarity::print(a.render());
        const auto pa2 = Similarity::print(a.render(256, 192, 1, 0.02, 0));
        // IMG_1.HEIC and IMG_1.jpg are one shot; IMG_2 is another shot of the scene.
        auto heic = photo(1, 100, pa, u"IMG_1.HEIC"_s);
        auto jpeg = photo(2, 101, pa, u"img_1.jpg"_s);
        auto second = photo(3, 130, pa2, u"IMG_2.HEIC"_s);
        heic.print.sharpness = jpeg.print.sharpness = 0;
        second.print.sharpness = 1;
        const auto groups = SimilarShots::groups({heic, jpeg, second});
        QCOMPARE(groups.size(), size_t(1));
        QCOMPARE(groups[0].shots.size(), 2);
        QCOMPARE(groups[0].shots[0], (QList<FileId>{1, 2}));
        QCOMPARE(groups[0].kept, (QList<FileId>{3}));
        QCOMPARE(groups[0].others, (QList<FileId>{1, 2}));
        // Only copies (one shot): nothing to clean up.
        QVERIFY(SimilarShots::groups({heic, jpeg}).empty());
        QVERIFY(SimilarShots::isCopy(photo(5, 10.2, pa, u"a.jpg"_s, 500), photo(5, 10.9, pa, u"b.jpg"_s, 500)));
        // Shots the user may not delete are not offered.
        auto locked = photo(4, 102, pa2, u"IMG_9.jpg"_s);
        locked.canDelete = false;
        locked.print.sharpness = 0;
        auto best = photo(6, 103, pa, u"IMG_10.jpg"_s);
        best.print.sharpness = 50;
        QVERIFY(SimilarShots::groups({locked, best}).empty());
    }

    void momentOfAPhoto()
    {
        const std::vector<std::tuple<FileId, double, double>> matches{
            {2, 1010, 0.95}, {3, 1500, 0.9}, {4, 3000, 0.9}, {5, 1005, 0.5}};
        // 1 at 1000: 2 (10 s later) and 3 (8 minutes after 2) chain; 4 is 25 minutes after 3; 5 is not alike enough.
        QCOMPARE(SimilarShots::moment(1, 1000, matches), (QList<FileId>{1, 2, 3}));
        QCOMPARE(SimilarShots::moment(1, 1000, {}), (QList<FileId>{1}));
    }

    // MARK: Insights

    void parsesAServerRecord()
    {
        const auto facts = ExifFacts::parse(nikon);
        QCOMPARE(facts.camera.value(), u"Nikon D700"_s);
        QVERIFY(!facts.lens);
        QCOMPARE(facts.focalLength.value(), 35.0);
        QCOMPARE(facts.chartFocalLength().value(), 35.0);
        QCOMPARE(facts.aperture.value(), 2.0);
        QCOMPARE(facts.iso.value(), 125);
        QCOMPARE(facts.exposure.value(), 0.001);
        QCOMPARE(facts.hour.value(), 5);
        QCOMPARE(PhotoInsights::exposureLine(facts), u"35 mm ƒ/2 1/1000 s ISO 125"_s);
    }

    void prefersThe35mmEquivalentForCharts()
    {
        const auto facts = ExifFacts::parse({{u"Make"_s, u"Apple"_s}, {u"Model"_s, u"iPhone 14 Pro"_s}, {u"FocalLength"_s, u"6.86"_s},
                                             {u"FocalLengthIn35mmFilm"_s, u"24"_s},
                                             {u"LensModel"_s, u"iPhone 14 Pro back triple camera 6.86mm f/1.78"_s}});
        QCOMPARE(facts.camera.value(), u"iPhone 14 Pro"_s);
        QCOMPARE(facts.focalLength.value(), 6.86);
        QCOMPARE(facts.chartFocalLength().value(), 24.0);
        QCOMPARE(facts.lens.value(), u"iPhone 14 Pro back triple camera 6.86mm f/1.78"_s);
    }

    void usesApexValuesAndDropsNonsense()
    {
        const auto apex = ExifFacts::parse({{u"ApertureValue"_s, u"3"_s}, {u"ShutterSpeedValue"_s, u"8"_s}});
        QVERIFY(std::abs(apex.aperture.value_or(0) - 2.828) < 0.01);
        QVERIFY(std::abs(apex.exposure.value_or(0) - 1.0 / 256) < 0.0001);
        const auto nonsense = ExifFacts::parse({{u"FNumber"_s, u"0/0"_s}, {u"FocalLength"_s, u"0"_s}, {u"ISOSpeedRatings"_s, u"abc"_s},
                                                {u"ExposureTime"_s, u"-1"_s}, {u"LensModel"_s, u"----"_s},
                                                {u"DateTimeOriginal"_s, u"0000:00:00 00:00:00"_s}});
        QVERIFY(nonsense.isEmpty());
        QVERIFY(!ExifFacts::parse({{u"LensModel"_s, u" 0 "_s}}).lens);
        QVERIFY(!ExifFacts::parse({{u"DateTimeOriginal"_s, u"2024:06:14 25:00:00"_s}}).hour);
        QCOMPARE(ExifFacts::parse({{u"DateTimeDigitized"_s, u"2024:06:14 23:59:59"_s}}).hour.value(), 23);
    }

    void cameraNames_data()
    {
        QTest::addColumn<QString>("make");
        QTest::addColumn<QString>("model");
        QTest::addColumn<QString>("expected");
        QTest::newRow("nikon") << u"NIKON CORPORATION"_s << u"NIKON D700"_s << u"Nikon D700"_s;
        QTest::newRow("canon") << u"Canon"_s << u"Canon EOS 5D Mark II"_s << u"Canon EOS 5D Mark II"_s;
        QTest::newRow("sony") << u"SONY"_s << u"ILCE-7RM3"_s << u"Sony ILCE-7RM3"_s;
        QTest::newRow("apple") << u"Apple"_s << u"iPhone X"_s << u"iPhone X"_s;
        QTest::newRow("olympus") << u"OLYMPUS IMAGING CORP."_s << u"E-M5"_s << u"Olympus E-M5"_s;
        QTest::newRow("fuji") << u"FUJIFILM"_s << u"X100V"_s << u"Fujifilm X100V"_s;
        QTest::newRow("no make") << QString() << u"X100V"_s << u"X100V"_s;
        QTest::newRow("unknown") << u"Acme Corp"_s << u"Acme 9000"_s << u"Acme 9000"_s;
        QTest::newRow("no model") << u"Acme"_s << QString() << u"Acme"_s;
        QTest::newRow("google") << u"Google"_s << u"Pixel 7"_s << u"Google Pixel 7"_s;
        QTest::newRow("padded") << u"NIKON"_s << u"COOLPIX P80  "_s << u"Nikon COOLPIX P80"_s;
    }

    void cameraNames()
    {
        QFETCH(QString, make);
        QFETCH(QString, model);
        QFETCH(QString, expected);
        QCOMPARE(ExifFacts::cameraName(make, model).value_or(QString()), expected);
        QVERIFY(!ExifFacts::cameraName(QString(), QString()));
        QVERIFY(!ExifFacts::cameraName(u" "_s, QString()));
    }

    void scalesPickTheNearestStop()
    {
        QCOMPARE(StopScale::shutter().stop(1.0 / 320), 1.0 / 250);
        QCOMPARE(StopScale::shutter().stop(1.0 / 1250), 1.0 / 1000);
        QCOMPARE(StopScale::shutter().stop(45), 30.0);
        QCOMPARE(StopScale::aperture().stop(1.7), 1.8);
        QCOMPARE(StopScale::iso().stop(125), 100.0);
        QCOMPARE(StopScale::iso().stop(300), 400.0);
        QCOMPARE(StopScale::focalLength().stop(4.15), 4.0);
        QCOMPARE(StopScale::focalLength().stop(33), 35.0);
        QCOMPARE(StopScale::focalLength().stop(2000), 1200.0);
        for (const auto *scale : {&StopScale::focalLength(), &StopScale::aperture(), &StopScale::iso(), &StopScale::shutter()}) {
            const auto &stops = scale->stops();
            for (size_t i = 0; i < stops.size(); ++i) {
                const auto [lower, upper] = scale->range(stops[i]);
                QVERIFY(lower <= stops[i] && stops[i] < upper);
                if (i > 0)
                    QCOMPARE(scale->range(stops[i - 1]).second, lower);
            }
            QCOMPARE(scale->range(stops.front()).first, 0.0);
            QVERIFY(std::isinf(scale->range(stops.back()).second));
        }
    }

    void filtersMatchTheBarsTheyCameFrom()
    {
        const auto facts = ExifFacts::parse(nikon);
        auto filter = [](const QString &text) { return InsightsFilter::fromString(text).value(); };
        QVERIFY(filter(u"camera:Nikon D700"_s).matches(facts));
        QVERIFY(!filter(u"camera:Nikon D750"_s).matches(facts));
        QVERIFY(filter(u"focal:35"_s).matches(facts));
        QVERIFY(!filter(u"focal:28"_s).matches(facts));
        QVERIFY(filter(u"aperture:2"_s).matches(facts));
        QVERIFY(filter(u"iso:100"_s).matches(facts));
        QVERIFY(filter(u"shutter:0.001"_s).matches(facts));
        QVERIFY(filter(u"hour:5"_s).matches(facts));
        QVERIFY(!filter(u"lens:50mm"_s).matches(facts));
        QVERIFY(!filter(u"focal:35"_s).matches(ExifFacts()));
        const auto keepers = filter(u"keepers:|Nikon D700"_s);
        QVERIFY(keepers.matches(facts, CullMark(0, CullFlag::Pick)));
        QVERIFY(!keepers.matches(facts, CullMark(2)));
        QVERIFY(!filter(u"keepers:50mm|"_s).matches(facts, CullMark(0, CullFlag::Pick)));
        QCOMPARE(filter(u"keepers:50mm|"_s).toString(), u"keepers:50mm|"_s);
        QCOMPARE(filter(u"focal:35"_s).toString(), u"focal:35"_s);
        QVERIFY(!InsightsFilter::fromString(u"focal:abc"_s));
        QVERIFY(!InsightsFilter::fromString(u"nothing"_s));
    }

    void keepersAndSummary()
    {
        QVERIFY(PhotoInsights::isKeeper(CullMark(0, CullFlag::Pick)));
        QVERIFY(PhotoInsights::isKeeper(CullMark(3)));
        QVERIFY(!PhotoInsights::isKeeper(CullMark(5, CullFlag::Reject)));
        QVERIFY(!PhotoInsights::isKeeper(CullMark(2)));
        std::vector<InsightsRow> rows;
        for (int i = 0; i < 6; ++i) {
            ExifFacts f;
            f.camera = u"Canon EOS 6D"_s;
            f.lens = u"EF50mm f/1.8 STM"_s;
            f.focalLength = 50;
            f.aperture = 1.8;
            f.iso = 100;
            f.exposure = 1.0 / 250;
            f.hour = 9;
            rows.push_back({f, i < 2 ? CullMark(0, CullFlag::Pick) : CullMark(0, CullFlag::Reject)});
        }
        for (int i = 0; i < 5; ++i) {
            ExifFacts f;
            f.camera = u"iPhone X"_s;
            f.focalLength = 4;
            f.focalLength35 = 28;
            f.iso = 25;
            f.hour = 18;
            rows.push_back({f, {}});
        }
        for (int i = 0; i < 4; ++i) {
            ExifFacts f;
            f.hour = 12;
            rows.push_back({f, {}});
        }
        const auto summary = PhotoInsights::summarize(rows);
        QCOMPARE(summary.analysed, 15);
        QCOMPARE(summary.withCameraData, 11);
        QCOMPARE(summary.reviewed, 6);
        QCOMPARE(summary.keepers, 2);
        QCOMPARE(summary.cameras.size(), size_t(2));
        QCOMPARE(summary.cameras[0].key, u"Canon EOS 6D"_s);
        QCOMPARE(summary.cameras[0].count, 6);
        QCOMPARE(summary.focalLengths.size(), size_t(2));
        QCOMPARE(summary.focalLengths[0].stop, 28.0);
        QCOMPARE(summary.focalLengths[1].count, 6);
        QCOMPARE(summary.isos[0].stop, 25.0);
        QCOMPARE(summary.hours[9], 6);
        QCOMPARE(summary.hours[18], 5);
        QCOMPARE(summary.keeperRates.size(), size_t(2));
        QCOMPARE(summary.keeperRates[0].lens, u"EF50mm f/1.8 STM"_s);
        QCOMPARE(summary.keeperRates[0].keepers, 2);
        QVERIFY(summary.keeperRates[1].lens.isEmpty());
        QCOMPARE(summary.keeperRates[1].camera, u"iPhone X"_s);
        // Nothing reviewed: no rates.
        std::vector<InsightsRow> unreviewed(10, InsightsRow{ExifFacts::parse(nikon), {}});
        QVERIFY(PhotoInsights::summarize(unreviewed).keeperRates.empty());
        QCOMPARE(PhotoInsights::shutterText(1.0 / 250), u"1/250 s"_s);
        QCOMPARE(PhotoInsights::shutterText(2), u"2 s"_s);
        QCOMPARE(PhotoInsights::apertureText(2.8), u"ƒ/2.8"_s);
        QCOMPARE(PhotoInsights::focalText(35), u"35 mm"_s);
        QCOMPARE(PhotoInsights::isoText(400), u"ISO 400"_s);
    }

    void exposureNumbersUseTheLocalesDecimalSeparator()
    {
        QLocale::setDefault(QLocale(QLocale::German, QLocale::Germany));
        QCOMPARE(PhotoInsights::apertureText(2.8), u"ƒ/2,8"_s);
        QCOMPARE(PhotoInsights::apertureText(0.95), u"ƒ/0,95"_s);
        QCOMPARE(PhotoInsights::apertureText(8), u"ƒ/8"_s);
        QCOMPARE(PhotoInsights::apertureText(10), u"ƒ/10"_s); // the zero of "10" stays
        QCOMPARE(PhotoInsights::shutterText(2.5), u"2,5 s"_s);
        QCOMPARE(PhotoInsights::shutterText(1.0 / 250), u"1/250 s"_s);
        QCOMPARE(PhotoInsights::focalText(1200), u"1200 mm"_s); // no grouping separator
        ExifFacts facts;
        facts.aperture = 1.8;
        facts.exposure = 0.5;
        QCOMPARE(PhotoInsights::exposureLine(facts), u"ƒ/1,8 0,5 s"_s);
        QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates));
        QCOMPARE(PhotoInsights::apertureText(2.8), u"ƒ/2.8"_s);
    }
};

QTEST_GUILESS_MAIN(TestCull)
#include "test_cull.moc"
