// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Memory films (SPEC-2026-11-27 §7.1 → Apple §15.1, §16.6): camera moves, the plan cut to a rhythm, map flights, film
// styles, their looks and scores, beat detection, travel numbers, the year in review and through the years. Cases
// ported from photos-apple: PhotosDomainTests/MemoryFilmTests.swift, FilmsR6Tests.swift, YearInReviewTests.swift.

#include "domain/FilmBeat.h"
#include "domain/FilmCamera.h"
#include "domain/FilmPlan.h"
#include "domain/FilmScore.h"
#include "domain/FilmStyle.h"
#include "domain/FilmThroughYears.h"
#include "domain/FilmTravel.h"
#include "domain/FilmYearReview.h"

#include <QTest>

#include <cmath>
#include <numbers>
#include <set>

using namespace ncp::domain;
using namespace Qt::StringLiterals;

namespace {

CalendarContext utc()
{
    return CalendarContext{QTimeZone::UTC, QLocale(QLocale::English, QLocale::UnitedStates)};
}

QDateTime dayTime(int y, int m, int d, int h = 12, int minute = 0)
{
    return QDateTime(QDate(y, m, d), QTime(h, minute), QTimeZone::UTC);
}

double day(int y, int m, int d, int h = 12, int minute = 0)
{
    return double(dayTime(y, m, d, h, minute).toSecsSinceEpoch());
}

GeoPoint geo(double latitude, double longitude)
{
    GeoPoint point;
    point.latitude = latitude;
    point.longitude = longitude;
    return point;
}

FilmShot shot(qint64 id, double date, FilmShot::Kind kind = FilmShot::Kind::Photo, double clip = 0, bool favorite = false,
              std::optional<GeoPoint> location = std::nullopt)
{
    FilmShot s;
    s.fileId = id;
    s.kind = kind;
    s.clip = clip;
    s.aspectRatio = 4.0 / 3;
    s.date = date;
    s.isFavorite = favorite;
    s.location = location;
    return s;
}

FilmPlan::Options options(FilmRhythm rhythm = FilmRhythm::steady(), FilmStyle style = FilmStyle::Cinematic)
{
    FilmPlan::Options o;
    o.rhythm = rhythm;
    o.style = style;
    o.calendar = utc();
    return o;
}

bool inside(const FilmCrop &crop, const FilmCrop &outer, double tolerance = 1e-9)
{
    return crop.x >= outer.x - tolerance && crop.y >= outer.y - tolerance && crop.maxX() <= outer.maxX() + tolerance
           && crop.maxY() <= outer.maxY() + tolerance;
}

bool near(double a, double b, double tolerance = 1e-9)
{
    return std::abs(a - b) < tolerance;
}

std::vector<double> shotLengths(const FilmPlan &plan)
{
    std::vector<double> result;
    for (const auto &segment : plan.segments()) {
        if (segment.kind == FilmSegment::Kind::Shot)
            result.push_back(segment.duration);
    }
    return result;
}

/// Shots a minute apart over `days` days (FilmsR6Tests' helper).
std::vector<FilmShot> styleShots(int count, int favourite = -1, int days = 1)
{
    std::vector<FilmShot> result;
    for (int index = 0; index < count; ++index) {
        const double seconds = 1'700'000'000 + double(index % days) * 86'400 + double(index) * 60;
        result.push_back(shot(index + 1, seconds, FilmShot::Kind::Photo, 0, index == favourite));
    }
    return result;
}

/// A repeatable random sequence (SplitMix64), so the signal tests do not depend on luck.
struct SeededRandom
{
    std::uint64_t state;
    std::uint64_t next()
    {
        state += 0x9E3779B97F4A7C15ULL;
        std::uint64_t value = state;
        value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ULL;
        value = (value ^ (value >> 27)) * 0x94D049BB133111EBULL;
        return value ^ (value >> 31);
    }
    /// −range…range.
    float uniform(float range) { return float((double(next() >> 11) / double(std::uint64_t(1) << 53)) * 2 - 1) * range; }
};

/// Clicks (short decaying noise bursts) at `tempo` from `offset`, over a quiet hum, at 11 025 Hz.
std::vector<float> clickTrack(double tempo, double offset, double seconds, double rate = 11'025)
{
    std::vector<float> samples(size_t(seconds * rate));
    SeededRandom generator{7};
    for (size_t index = 0; index < samples.size(); ++index)
        samples[index] = 0.02f * float(std::sin(double(index) * 2 * std::numbers::pi * 110 / rate));
    double beat = offset;
    while (beat < seconds) {
        const auto start = size_t(beat * rate);
        for (size_t step = 0; step < size_t(0.03 * rate) && start + step < samples.size(); ++step) {
            const auto decay = float(std::exp(-double(step) / (0.008 * rate)));
            samples[start + step] += 0.8f * decay * generator.uniform(1);
        }
        beat += 60 / tempo;
    }
    return samples;
}

} // namespace

class TestFilms : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    // MARK: Ken Burns

    void landscapePhotosFillTheFrameWithTheFilmsShape()
    {
        const auto [crop, fits] = KenBurns::base(4.0 / 3, 16.0 / 9);
        QVERIFY(!fits);
        QCOMPARE(crop.width, 1.0);
        QVERIFY(near(crop.width * 4 / 3 / crop.height, 16.0 / 9));
        QVERIFY(near(crop.midY(), 0.5));
    }

    void portraitPhotosInALandscapeFilmAreShownWholeOverABlur()
    {
        const auto [crop, fits] = KenBurns::base(3.0 / 4, 16.0 / 9);
        QVERIFY(fits);
        QCOMPARE(crop.height, 1.0);
        QVERIFY(crop.width > 1);
        QVERIFY(near(crop.midX(), 0.5));
        QVERIFY(!KenBurns::base(3.0 / 4, 9.0 / 16).fits);
    }

    void theCameraMovesTowardsTheFacesAndStaysInsideThePicture()
    {
        const FilmCrop face{0.7, 0.2, 0.12, 0.16};
        for (int seed = 0; seed < 6; ++seed) {
            const auto motion = KenBurns::motion(4.0 / 3, 16.0 / 9, face, seed, false);
            QVERIFY2(inside(motion.from, FilmCrop::full()) && inside(motion.to, FilmCrop::full()), qPrintable(QString::number(seed)));
            const FilmCrop close = motion.from.width < motion.to.width ? motion.from : motion.to;
            QVERIFY2(close.midX() > 0.5, qPrintable(QString::number(seed)));
            QVERIFY(near(close.width * 4 / 3 / close.height, 16.0 / 9, 1e-6));
        }
        const auto zoomIn = KenBurns::motion(4.0 / 3, 16.0 / 9, face, 0, false);
        QVERIFY(zoomIn.to.width < zoomIn.from.width);
        const auto pullBack = KenBurns::motion(4.0 / 3, 16.0 / 9, face, 1, false);
        QVERIFY(pullBack.from.width < pullBack.to.width);
    }

    void aFocusTooLargeToZoomInOnKeepsItInView()
    {
        const auto motion = KenBurns::motion(4.0 / 3, 16.0 / 9, FilmCrop{0.05, 0.1, 0.9, 0.7}, 0, false);
        QVERIFY(motion.to.width >= 0.9 - 1e-9);
    }

    void reduceMotionKeepsTheCameraStill()
    {
        const auto motion = KenBurns::motion(4.0 / 3, 16.0 / 9, FilmCrop{0.1, 0.1, 0.1, 0.1}, 2, true);
        QVERIFY(motion.from == motion.to);
        QVERIFY(motion.crop(0.5) == motion.from);
    }

    void theMoveIsEasedAndClamped()
    {
        const KenBurns::Motion motion{FilmCrop::full(), FilmCrop{0.5, 0.5, 0.5, 0.5}, false};
        QVERIFY(motion.crop(-1) == FilmCrop::full());
        QVERIFY(motion.crop(2) == motion.to);
        QVERIFY(near(motion.crop(0.5).x, 0.25));
        QVERIFY(motion.crop(0.1).x < 0.05);
    }

    void facesInRoundPicturesAreSquareAndInsideThePhoto()
    {
        const FilmCrop face{0.6, 0.1, 0.2, 0.3};
        for (const double aspect : {4.0 / 3, 3.0 / 4, 1.0, 3.0}) {
            const FilmCrop square = KenBurns::square(face, aspect);
            QVERIFY(near(square.width * aspect, square.height));
            QVERIFY(inside(square, FilmCrop::full()));
        }
        const FilmCrop whole = KenBurns::square(FilmCrop::full(), 2);
        QVERIFY(whole.height == 1 && whole.width == 0.5);
    }

    // MARK: Rhythm and plan

    void shotsLastAWholeNumberOfBeatsAtACalmPace()
    {
        QCOMPARE(FilmRhythm::steady().beatsPerShot(), 4);
        QCOMPARE((FilmRhythm{0.5, 0, true}.beatsPerShot()), 8);
        QCOMPARE((FilmRhythm{60.0 / 90, 0, true}.beatsPerShot()), 4);
        QCOMPARE((FilmRhythm{0.25, 0, true}.beatsPerShot()), 16);
        const FilmRhythm rhythm{0.5, 0.2, true};
        QVERIFY(near(rhythm.beatAtOrAfter(1.0), 1.2));
        QVERIFY(near(rhythm.beatAtOrAfter(1.2), 1.2));
    }

    void aFilmOpensWithItsTitleAndCutsOnTheBeat()
    {
        const FilmRhythm rhythm{0.5, 0.1, true};
        std::vector<FilmShot> shots;
        for (int i = 0; i < 6; ++i)
            shots.push_back(shot(i + 1, day(2025, 7, 1, 10 + i)));
        auto o = options(rhythm);
        o.cover = 3;
        const FilmPlan plan = FilmPlan::memory(shots, o);
        QCOMPARE(plan.segments().front().kind, FilmSegment::Kind::Title);
        QCOMPARE(plan.cover(), std::optional(2));
        for (size_t i = 1; i < plan.segments().size(); ++i) {
            const double beats = (plan.segments()[i].start - rhythm.phase) / rhythm.beat;
            QVERIFY(near(beats, std::round(beats), 1e-6));
        }
        QCOMPARE(plan.segments()[1].transition, rhythm.beat);
        QCOMPARE(plan.segments()[2].transition, 0.0);
        for (size_t i = 1; i < plan.segments().size(); ++i)
            QVERIFY(near(plan.segments()[i - 1].end(), plan.segments()[i].start));
        QVERIFY(near(plan.segments().back().duration, 8 * 0.5 + FilmPlan::fade));
    }

    void withoutMusicEveryPictureDissolvesInASteadyRhythm()
    {
        std::vector<FilmShot> shots;
        for (int i = 0; i < 4; ++i)
            shots.push_back(shot(i + 1, day(2025, 7, 1, 10 + i)));
        const FilmPlan plan = FilmPlan::memory(shots, options());
        for (size_t i = 1; i < plan.segments().size(); ++i)
            QCOMPARE(plan.segments()[i].transition, 0.8);
        QVERIFY(near(plan.segments()[2].duration, 3.2));
    }

    void favouritesStayLongerAndVideosPlayTheirLength()
    {
        const std::vector<FilmShot> shots{
            shot(1, day(2025, 7, 1, 10), FilmShot::Kind::Photo, 0, true),
            shot(2, day(2025, 7, 1, 11), FilmShot::Kind::Video, 5.3),
            shot(3, day(2025, 7, 1, 12), FilmShot::Kind::Video, 60),
            shot(4, day(2025, 7, 1, 13), FilmShot::Kind::Video, 0.5),
            shot(5, day(2025, 7, 1, 14), FilmShot::Kind::LivePhoto, 3),
        };
        const FilmPlan plan = FilmPlan::memory(shots, options());
        QHash<int, double> lengths;
        for (const auto &segment : plan.segments()) {
            if (segment.kind == FilmSegment::Kind::Shot)
                lengths.insert(segment.index, segment.duration);
        }
        QVERIFY(near(lengths[0], 6.4));
        QVERIFY(near(lengths[1], 4.8));
        QVERIFY(near(lengths[2], 9.6));
        QVERIFY(near(lengths[3], 1.6));
        QVERIFY(lengths[4] >= 3.2 && lengths[4] < 3.2 + 1 + FilmPlan::fade + 0.01);
    }

    void longMemoriesKeepTheirFavouritesAndASpreadOfTheRest()
    {
        std::vector<FilmShot> shots;
        for (int i = 0; i < 200; ++i)
            shots.push_back(shot(i, day(2025, 1, 1) + double(i) * 3600, FilmShot::Kind::Photo, 0, i % 50 == 7));
        const auto chosen = FilmPlan::select(shots, 60);
        QCOMPARE(chosen.size(), size_t(60));
        std::set<qint64> favourites;
        for (const auto &s : chosen) {
            if (s.isFavorite)
                favourites.insert(s.fileId);
        }
        QCOMPARE(favourites, (std::set<qint64>{7, 57, 107, 157}));
        QVERIFY(std::is_sorted(chosen.begin(), chosen.end(), [](const FilmShot &a, const FilmShot &b) { return a.date < b.date; }));
        QCOMPARE(chosen.front().fileId, qint64(0));
        QVERIFY(chosen.back().fileId > 180);
    }

    void layersCrossFadeAndTheFilmFadesInAndOut()
    {
        std::vector<FilmShot> shots;
        for (int i = 0; i < 3; ++i)
            shots.push_back(shot(i + 1, day(2025, 7, 1, 10 + i)));
        const FilmPlan plan = FilmPlan::memory(shots, options());
        const FilmSegment second = plan.segments()[2];
        const auto during = plan.layers(second.start + second.transition / 2);
        QCOMPARE(during.size(), size_t(2));
        QCOMPARE(during[0].segment, 1);
        QCOMPARE(during[1].segment, 2);
        QVERIFY(near(during[1].opacity, 0.5));
        QCOMPARE(during[0].opacity, 1.0);
        const auto after = plan.layers(second.start + second.transition + 0.1);
        QCOMPARE(after.size(), size_t(1));
        QCOMPARE(after[0].segment, 2);
        QVERIFY(during[0].progress > 0.5 && during[0].progress < 1);
        QCOMPARE(plan.brightness(0), 0.0);
        QCOMPARE(plan.brightness(1), 1.0);
        QCOMPARE(plan.brightness(plan.duration()), 0.0);
    }

    void skipAndBackMoveBetweenSegments()
    {
        std::vector<FilmShot> shots;
        for (int i = 0; i < 3; ++i)
            shots.push_back(shot(i + 1, day(2025, 7, 1, 10 + i)));
        const FilmPlan plan = FilmPlan::memory(shots, options());
        const FilmSegment first = plan.segments()[1];
        QCOMPARE(plan.nextStart(0), std::optional(first.start));
        QCOMPARE(plan.previousStart(first.start + 2), first.start);
        QCOMPARE(plan.previousStart(first.start + 0.5), 0.0);
        QCOMPARE(plan.nextStart(plan.duration() - 0.1), std::nullopt);
        QCOMPARE(plan.segmentIndex(-1), std::optional(0));
        QCOMPARE(plan.upcomingShots(0, 1), std::vector<int>{*plan.cover()});
    }

    void tripsFlyBetweenDistantStopsOnly()
    {
        const GeoPoint lisbon = geo(38.72, -9.14);
        const GeoPoint sintra = geo(38.80, -9.38); // 22 km: the same stop
        const GeoPoint porto = geo(41.15, -8.61);
        std::vector<FilmShot> shots;
        for (int i = 0; i < 4; ++i)
            shots.push_back(shot(i + 1, day(2025, 7, 1, 8 + i), FilmShot::Kind::Photo, 0, false, lisbon));
        shots.push_back(shot(5, day(2025, 7, 1, 13), FilmShot::Kind::Photo, 0, false, sintra));
        for (int i = 0; i < 3; ++i)
            shots.push_back(shot(i + 6, day(2025, 7, 3, 10 + i), FilmShot::Kind::Photo, 0, false, porto));
        auto o = options();
        o.flights = true;
        const FilmPlan plan = FilmPlan::memory(shots, o);
        std::vector<size_t> flights;
        for (size_t i = 0; i < plan.segments().size(); ++i) {
            if (plan.segments()[i].kind == FilmSegment::Kind::Flight)
                flights.push_back(i);
        }
        QCOMPARE(flights.size(), size_t(1));
        const FilmSegment &flight = plan.segments()[flights[0]];
        QVERIFY(TravelRoute::distance(flight.from, lisbon) < 25);
        QVERIFY(TravelRoute::distance(flight.to, porto) < 1);
        const FilmSegment &next = plan.segments()[flights[0] + 1];
        QVERIFY(next.kind == FilmSegment::Kind::Shot && next.index == 5);
        QCOMPARE(FilmPlan::memory(shots, options()).segments().size(), plan.segments().size() - 1);
    }

    void cardFilmsShowEachCardForAboutAPicture()
    {
        const FilmPlan plan = FilmPlan::cards(5);
        QCOMPARE(plan.segments().size(), size_t(5));
        for (int i = 0; i < 5; ++i)
            QVERIFY(plan.segments()[size_t(i)].kind == FilmSegment::Kind::Card && plan.segments()[size_t(i)].index == i);
        QCOMPARE(plan.segments()[0].transition, 0.0);
        QVERIFY(near(plan.duration(), 5 * 3.2 + FilmPlan::fade));
    }

    // MARK: Map flight

    void theFlightStartsOverTheFirstStopAndEndsOverTheSecond()
    {
        const FilmPoint from{0.2, 0.6};
        const FilmPoint to{0.8, 0.4};
        const FilmCrop start = MapFlight::camera(0, from, to, false);
        const FilmCrop middle = MapFlight::camera(0.5, from, to, false);
        const FilmCrop end = MapFlight::camera(1, from, to, false);
        QVERIFY(start.width < 1 && std::abs(start.midX() - 0.2) < 0.1);
        QVERIFY(middle == FilmCrop::full());
        QVERIFY(std::abs(end.midX() - 0.8) < 0.1);
        QVERIFY(MapFlight::camera(0.3, from, to, true) == FilmCrop::full());
        QVERIFY(MapFlight::travelled(0) == 0 && MapFlight::travelled(1) == 1);
        const FilmPoint head = MapFlight::point(1, from, to);
        QVERIFY(near(head.x, 0.8) && near(head.y, 0.4));
    }

    void theFlightsRegionHasTheFramesShapeAndRoomAroundTheStops()
    {
        const auto region = MapFlight::region(geo(38.72, -9.14), geo(41.15, -8.61), 16.0 / 9);
        QVERIFY(region.latitudeSpan >= (41.15 - 38.72) * 1.8 - 1e-9);
        const double squeeze = std::cos(region.centreLatitude * std::numbers::pi / 180);
        QVERIFY(near(region.longitudeSpan * squeeze / region.latitudeSpan, 16.0 / 9, 1e-6));
        // The stops are inside the picture.
        const FilmPoint a = MapFlight::place(geo(38.72, -9.14), region);
        QVERIFY(a.x > 0 && a.x < 1 && a.y > 0 && a.y < 1);
    }

    // MARK: Styles (FilmsR6Tests)

    void cinematicIsRoundFivesFilm()
    {
        const FilmPlan old = FilmPlan::memory(styleShots(5), options());
        const FilmPlan cinematic = FilmPlan::memory(styleShots(5), options(FilmRhythm::steady(), FilmStyle::Cinematic));
        QVERIFY(old.segments() == cinematic.segments());
        QVERIFY(FilmStyles::steadyRhythm(FilmStyle::Cinematic) == FilmRhythm::steady());
        QCOMPARE(FilmRhythm::steady().beatsPerShot(FilmStyles::shotSeconds(FilmStyle::Cinematic)), FilmRhythm::steady().beatsPerShot());
    }

    void upbeatCutsFasterAndCalmSlowerThanCinematic()
    {
        auto averageShot = [](FilmStyle style) {
            auto lengths = shotLengths(FilmPlan::memory(styleShots(8), options(FilmStyles::steadyRhythm(style), style)));
            lengths.pop_back();
            double sum = 0;
            for (const double l : lengths)
                sum += l;
            return sum / double(lengths.size());
        };
        QVERIFY(averageShot(FilmStyle::Upbeat) < averageShot(FilmStyle::Cinematic) * 0.7);
        QVERIFY(averageShot(FilmStyle::Calm) > averageShot(FilmStyle::Cinematic) * 1.3);
        const FilmRhythm music{0.5, 0, true};
        const double upbeat = shotLengths(FilmPlan::memory(styleShots(4), options(music, FilmStyle::Upbeat))).front();
        const double calm = shotLengths(FilmPlan::memory(styleShots(4), options(music, FilmStyle::Calm))).front();
        QVERIFY(upbeat < calm);
        QVERIFY(near(std::round(upbeat / 0.5), upbeat / 0.5));
    }

    void calmDissolvesEveryPictureEvenToMusicAndUpbeatCutsOnTheBeat()
    {
        const FilmRhythm music{0.6, 0, true};
        const FilmPlan calm = FilmPlan::memory(styleShots(5), options(music, FilmStyle::Calm));
        const FilmPlan upbeat = FilmPlan::memory(styleShots(5), options(music, FilmStyle::Upbeat));
        for (size_t i = 2; i < calm.segments().size(); ++i)
            QVERIFY(calm.segments()[i].transition > 1);
        for (size_t i = 2; i < upbeat.segments().size(); ++i)
            QCOMPARE(upbeat.segments()[i].transition, 0.0);
    }

    void favouritesStayLongerExceptInTheCalmStyle()
    {
        const auto plain = shotLengths(FilmPlan::memory(styleShots(3, 1), options()));
        QVERIFY(plain[1] > plain[0]);
        const auto calm = shotLengths(
            FilmPlan::memory(styleShots(3, 1), options(FilmStyles::steadyRhythm(FilmStyle::Calm), FilmStyle::Calm)));
        QCOMPARE(calm[1], calm[0]);
    }

    void aSlideshowKeepsAllItsPhotosInItsOrder()
    {
        auto shots = styleShots(80);
        std::reverse(shots.begin(), shots.end());
        auto o = options();
        o.keepsOrder = true;
        const FilmPlan plan = FilmPlan::memory(shots, o);
        QCOMPARE(plan.shots().size(), shots.size());
        for (size_t i = 0; i < shots.size(); ++i)
            QCOMPARE(plan.shots()[i].fileId, shots[i].fileId);
        QCOMPARE(int(FilmPlan::memory(shots, options()).shots().size()), FilmPlan::shotLimit);
    }

    void eachStylesScoreGivesItsPacing()
    {
        for (const FilmStyle style : FilmStyles::all) {
            const FilmScore score(FilmStyles::score(style));
            const double seconds = double(score.rhythm().beatsPerShot(FilmStyles::shotSeconds(style))) * score.beat();
            QVERIFY2(std::abs(seconds - FilmStyles::shotSeconds(style)) < 0.8, qPrintable(FilmStyles::name(style)));
        }
    }

    void stylesHaveTheAppleAppsNames()
    {
        for (const FilmStyle style : FilmStyles::all)
            QCOMPARE(FilmStyles::fromName(FilmStyles::name(style)), std::optional(style));
        QCOMPARE(FilmStyles::name(FilmStyle::BlackAndWhite), u"blackAndWhite"_s);
        QCOMPARE(FilmStyles::fromName(u"disco"_s), std::nullopt);
    }

    // MARK: Looks

    void theCinematicLookChangesNothing()
    {
        const FilmLook look = FilmStyles::look(FilmStyle::Cinematic);
        QVERIFY(!look.gradesColour());
        QVERIFY(!look.isAnimated());
        const auto colour = look.graded({0.2, 0.5, 0.9});
        QVERIFY(near(colour.r, 0.2) && near(colour.g, 0.5) && near(colour.b, 0.9));
    }

    void blackAndWhiteHasNoColourAndSuperEightIsWarm()
    {
        const auto grey = FilmStyles::look(FilmStyle::BlackAndWhite).graded({0.8, 0.3, 0.1});
        QVERIFY(near(grey.r, grey.g) && near(grey.g, grey.b));
        const auto warm = FilmStyles::look(FilmStyle::SuperEight).graded({0.5, 0.5, 0.5});
        QVERIFY(warm.r > warm.b);
        QVERIFY(FilmStyles::look(FilmStyle::SuperEight).graded({0, 0, 0}).g > 0.02);
    }

    void theHomeMovieGateJittersAndFlickersTheSameEverywhere()
    {
        const FilmLook look = FilmStyles::look(FilmStyle::SuperEight);
        QSet<QString> offsets;
        for (int frame = 0; frame < 60; ++frame) {
            const double time = double(frame) / 30;
            const auto jitter = look.jitterOffset(time);
            QVERIFY(jitter == look.jitterOffset(time));
            QVERIFY(std::abs(jitter.x) <= look.jitter && std::abs(jitter.y) <= look.jitter * 2.5);
            QVERIFY((look.overscan() - 1) / 2 >= std::abs(jitter.y));
            const double light = look.light(time);
            QVERIFY(light <= 1 && light >= 1 - look.flicker);
            offsets.insert(QString::number(jitter.x) + u',' + QString::number(jitter.y));
        }
        QVERIFY(offsets.size() > 20 && offsets.size() <= 36);
        QVERIFY(FilmStyles::look(FilmStyle::Calm).jitterOffset(1.3) == FilmLook::Offset{});
    }

    // MARK: Score

    void scoresLoopInsideTheirLengthInTune()
    {
        for (const FilmMood mood :
             {FilmMood::Cinematic, FilmMood::Upbeat, FilmMood::Nostalgic, FilmMood::HomeMovie, FilmMood::Ambient}) {
            const FilmScore score(mood);
            QVERIFY2(score.length() > 20 && score.length() < 80, qPrintable(FilmScore::moodName(mood)));
            QVERIFY(!score.notes.empty());
            bool startsOnTheBeat = false;
            for (const auto &note : score.notes) {
                QVERIFY(note.start >= 0 && note.start < score.length());
                QVERIFY(note.length > 0);
                QVERIFY(note.velocity > 0 && note.velocity <= 1);
                if (note.instrument != FilmScore::Instrument::Kick && note.instrument != FilmScore::Instrument::Hat
                    && note.instrument != FilmScore::Instrument::Shaker)
                    QVERIFY(note.pitch >= 24 && note.pitch <= 96);
                startsOnTheBeat = startsOnTheBeat || note.start == 0;
            }
            QVERIFY(score.rhythm().isMusical && score.rhythm().phase == 0);
            QVERIFY(startsOnTheBeat);
        }
        QVERIFY(FilmScore(FilmMood::Upbeat) == FilmScore(FilmMood::Upbeat));
        QVERIFY(near(FilmScore::frequency(69), 440));
    }

    // MARK: Travel (YearInReviewTests)

    void distancesAreGreatCircleKilometres()
    {
        const GeoPoint lisbon = geo(38.7223, -9.1393);
        const GeoPoint porto = geo(41.1579, -8.6291);
        const GeoPoint madrid = geo(40.4168, -3.7038);
        QVERIFY(std::abs(TravelRoute::distance(lisbon, porto) - 274) < 3);
        QVERIFY(std::abs(TravelRoute::distance(lisbon, madrid) - 503) < 5);
        QCOMPARE(TravelRoute::distance(lisbon, lisbon), 0.0);
        QVERIFY(!filmGeoPoint(0.0, 0.0));
        QVERIFY(!filmGeoPoint(91.0, 0.5));
        QVERIFY(!filmGeoPoint(std::nullopt, 3.0));
    }

    void stopsFollowTheOrderOfTheDaysAndIgnoreAOnePhotoDetour()
    {
        const GeoPoint lisbon = geo(38.7223, -9.1393);
        const GeoPoint porto = geo(41.1579, -8.6291);
        const GeoPoint madrid = geo(40.4168, -3.7038);
        std::vector<TravelRoute::Point> points{
            {lisbon, day(2025, 5, 1), u"Lisbon"_s},     {lisbon, day(2025, 5, 2), u"Lisbon"_s},
            {madrid, day(2025, 5, 2, 13), {}},          {lisbon, day(2025, 5, 2, 14), u"Belém"_s},
            {porto, day(2025, 5, 4), u"Porto"_s},       {lisbon, day(2025, 5, 6), u"Lisbon"_s},
        };
        // Shuffled: the order of the days counts, not the order given.
        std::swap(points[0], points[4]);
        std::swap(points[1], points[3]);
        const auto stops = TravelRoute::stops(points);
        QCOMPARE(stops.size(), size_t(3));
        QCOMPARE(stops[0].name, u"Lisbon"_s);
        QCOMPARE(stops[1].name, u"Porto"_s);
        QCOMPARE(stops[2].name, u"Lisbon"_s);
        QCOMPARE(stops[0].members.size(), size_t(3));
        QVERIFY(std::abs(TravelRoute::kilometres(stops) - 2 * TravelRoute::distance(lisbon, porto)) < 1);
    }

    void travelStatsCountPlacesAndCountriesMostPhotographedFirst()
    {
        const GeoPoint lisbon = geo(38.7223, -9.1393);
        const GeoPoint madrid = geo(40.4168, -3.7038);
        const TravelStats stats({
            {lisbon, day(2025, 5, 1), u"Lisbon"_s, u"Portugal"_s},
            {lisbon, day(2025, 5, 1, 13), u"Lisbon"_s, u"Portugal"_s},
            {madrid, day(2025, 6, 1), u"Madrid"_s, u"Spain"_s},
            {std::nullopt, day(2025, 7, 1), u" "_s, {}},
        });
        QCOMPARE(stats.places, (QStringList{u"Lisbon"_s, u"Madrid"_s}));
        QCOMPARE(stats.countries, (QStringList{u"Portugal"_s, u"Spain"_s}));
        QVERIFY(std::abs(stats.kilometres - TravelRoute::distance(lisbon, madrid)) < 1);
    }

    // MARK: Year in review

    void theNumbersOfAYear()
    {
        std::vector<YearReviewItem> items;
        auto item = [](qint64 id, double date, bool video = false, bool favorite = false) {
            YearReviewItem i;
            i.fileId = id;
            i.date = date;
            i.isVideo = video;
            i.isFavorite = favorite;
            return i;
        };
        for (int hour = 0; hour < 12; ++hour)
            items.push_back(item(100 + hour, day(2025, 7, 14, 8, hour), false, hour == 3));
        for (int date = 1; date <= 5; ++date)
            items.push_back(item(200 + date, day(2025, 3, date)));
        items.push_back(item(300, day(2025, 3, 9), true));
        items.push_back(item(400, day(2024, 12, 31)));
        const YearInReview review(2025, items, {}, utc());
        QCOMPARE(review.photos, 17);
        QCOMPARE(review.videos, 1);
        QCOMPARE(review.favorites, 1);
        QCOMPARE(review.activeDays, 7);
        QCOMPARE(review.busiestDay->count, 12);
        QCOMPARE(review.busiestDay->cover, qint64(103));
        QCOMPARE(review.busiestDay->date, dayTime(2025, 7, 14, 0));
        QCOMPARE(review.longestStreak->days, 5);
        QCOMPARE(review.longestStreak->start, dayTime(2025, 3, 1, 0));
        QVERIFY(review.topMonth == (YearInReview::Month{7, 12}));
        QVERIFY(review.months[2] == 6 && review.months[6] == 12 && review.months.size() == 12);
        QCOMPARE(review.bestOf.first(), qint64(103));
        QCOMPARE(review.bestOf.size(), 9);
        QVERIFY(!review.bestOf.contains(300));
        using C = YearInReview::Card;
        QCOMPARE(review.cards(), (QList<C>{C::Intro, C::BusiestDay, C::Streak, C::Favorites, C::BestOf}));
    }

    void peopleAreNamedOnlyAndHiddenPeopleStayHidden()
    {
        auto item = [](qint64 id, double date, QStringList people) {
            YearReviewItem i;
            i.fileId = id;
            i.date = date;
            i.people = std::move(people);
            return i;
        };
        const std::vector<YearReviewItem> items{
            item(1, day(2025, 1, 1), {u"Ada"_s, u"17"_s}), item(2, day(2025, 1, 2), {u"Ada"_s, u"Ada"_s}),
            item(3, day(2025, 1, 3), {u"Grace"_s}),       item(4, day(2025, 1, 4), {u"Secret"_s}),
            item(5, day(2025, 1, 5), {u"Secret"_s}),
        };
        const YearInReview review(2025, items, {u"Secret"_s}, utc());
        QCOMPARE(review.people.size(), 2);
        QCOMPARE(review.people[0].name, u"Ada"_s);
        QCOMPARE(review.people[1].name, u"Grace"_s);
        QCOMPARE(review.people[0].count, 2);
        QVERIFY(review.cards().contains(YearInReview::Card::People));
    }

    void petsSnowAndBeachComeFromLabels()
    {
        auto item = [](qint64 id, double date, QSet<QString> labels) {
            YearReviewItem i;
            i.fileId = id;
            i.date = date;
            i.labels = std::move(labels);
            return i;
        };
        std::vector<YearReviewItem> items;
        for (int i = 1; i <= 4; ++i)
            items.push_back(item(i, day(2025, 2, i), {u"dog"_s, u"grass"_s}));
        items.push_back(item(10, day(2025, 1, 20), {u"snow"_s, u"mountain"_s}));
        items.push_back(item(11, day(2025, 12, 1), {u"snow"_s}));
        items.push_back(item(12, day(2025, 8, 3), {u"beach"_s, u"sky"_s}));
        items.push_back(item(13, day(2025, 3, 3), {u"cat"_s}));
        const YearInReview review(2025, items, {}, utc());
        QCOMPARE(review.pets.size(), 2);
        QCOMPARE(review.pets[0].name, u"dog"_s);
        QCOMPARE(review.pets[1].name, u"cat"_s);
        QCOMPARE(review.pets[0].count, 4);
        QCOMPARE(review.firstSnow->fileId, qint64(10));
        QCOMPARE(review.firstBeach->fileId, qint64(12));
        const auto cards = review.cards();
        QVERIFY(cards.contains(YearInReview::Card::Pets) && cards.contains(YearInReview::Card::FirstSnow)
                && cards.contains(YearInReview::Card::FirstBeach));
        for (auto &i : items)
            i.labels.clear();
        const auto plain = YearInReview(2025, items, {}, utc()).cards();
        QVERIFY(!plain.contains(YearInReview::Card::Pets) && !plain.contains(YearInReview::Card::FirstSnow));
    }

    void travelNeedsMoreThanOnePlaceOrAJourney()
    {
        const GeoPoint lisbon = geo(38.7223, -9.1393);
        const GeoPoint porto = geo(41.1579, -8.6291);
        auto item = [](qint64 id, double date, GeoPoint location, QString place, QString country = {}) {
            YearReviewItem i;
            i.fileId = id;
            i.date = date;
            i.location = location;
            i.place = std::move(place);
            i.country = std::move(country);
            return i;
        };
        std::vector<YearReviewItem> home{item(1, day(2025, 1, 1), lisbon, u"Lisbon"_s), item(2, day(2025, 1, 2), lisbon, u"Lisbon"_s)};
        QVERIFY(!YearInReview(2025, home, {}, utc()).cards().contains(YearInReview::Card::Travel));
        home.push_back(item(3, day(2025, 4, 1), porto, u"Porto"_s, u"Portugal"_s));
        const YearInReview review(2025, home, {}, utc());
        QVERIFY(review.cards().contains(YearInReview::Card::Travel));
        QCOMPARE(review.travel.places, (QStringList{u"Lisbon"_s, u"Porto"_s}));
        QVERIFY(review.travel.kilometres > 270);
    }

    void theReviewIsOfferedAroundNewYear()
    {
        QCOMPARE(YearInReview::seasonalYear(dayTime(2025, 12, 2), utc()), std::optional(2025));
        QCOMPARE(YearInReview::seasonalYear(dayTime(2026, 1, 20), utc()), std::optional(2025));
        QCOMPARE(YearInReview::seasonalYear(dayTime(2026, 2, 1), utc()), std::nullopt);
        QCOMPARE(YearInReview::seasonalYear(dayTime(2026, 11, 30), utc()), std::nullopt);
    }

    // MARK: Beat detection

    void theBeatOfAClickTrackIsFound_data()
    {
        QTest::addColumn<double>("tempo");
        QTest::addColumn<double>("offset");
        QTest::newRow("100") << 100.0 << 0.25;
        QTest::newRow("128") << 128.0 << 0.6;
        QTest::newRow("75") << 75.0 << 0.1;
        // memory-perf: whole tempos whose period is not a whole number of analysis windows (120 BPM: 21.5) were taken at
        // half their tempo (120 as 60, 140 as 70).
        QTest::newRow("60") << 60.0 << 0.3;
        QTest::newRow("90") << 90.0 << 0.45;
        QTest::newRow("120") << 120.0 << 0.2;
        QTest::newRow("140") << 140.0 << 0.15;
        QTest::newRow("170") << 170.0 << 0.05;
    }

    void theBeatOfAClickTrackIsFound()
    {
        QFETCH(double, tempo);
        QFETCH(double, offset);
        const auto rhythm = BeatDetection::rhythm(clickTrack(tempo, offset, 30), 11'025);
        QVERIFY(rhythm);
        QVERIFY(rhythm->isMusical);
        QVERIFY2(std::abs(rhythm->tempo() - tempo) < 2, qPrintable(QString::number(rhythm->tempo())));
        const double period = 60 / tempo;
        const double distance = std::fmod(rhythm->phase - offset, period);
        const double wrapped = std::min(std::abs(distance), period - std::abs(distance));
        QVERIFY2(wrapped < 0.05, qPrintable(QString::number(rhythm->phase)));
    }

    void weakOffBeatsKeepTheSlowerTempo()
    {
        // memory-perf: an 80 BPM beat with quieter eighths between the beats is 80 BPM, not 160.
        auto beat = clickTrack(80, 0.2, 30);
        const auto offBeats = clickTrack(80, 0.2 + 60.0 / 160, 30);
        for (size_t index = 0; index < beat.size(); ++index)
            beat[index] += 0.25f * offBeats[index];
        const auto rhythm = BeatDetection::rhythm(beat, 11'025);
        QVERIFY(rhythm);
        QVERIFY2(std::abs(rhythm->tempo() - 80) < 2, qPrintable(QString::number(rhythm->tempo())));
    }

    void noiseAndSilenceHaveNoBeat()
    {
        SeededRandom generator{7};
        std::vector<float> noise(11'025 * 20);
        for (auto &sample : noise)
            sample = generator.uniform(0.3f);
        QCOMPARE(BeatDetection::rhythm(noise, 11'025), std::nullopt);
        QCOMPARE(BeatDetection::rhythm(std::vector<float>(11'025 * 20, 0.0f), 11'025), std::nullopt);
        QCOMPARE(BeatDetection::rhythm({0.5f, -0.5f}, 11'025), std::nullopt);
    }

    // MARK: Through the years

    void theYearsAreDividedSoTheFilmHasAGoodLength()
    {
        using namespace ThroughTheYears;
        auto sample = [](qint64 id, double date) { return Sample{id, date, FilmCrop{0.4, 0.3, 0.2, 0.26}, false, 1}; };
        QCOMPARE(period({sample(1, day(2020, 1, 10)), sample(2, day(2023, 6, 10))}, utc()), Period::Month);
        QCOMPARE(period({sample(1, day(2014, 1, 10)), sample(2, day(2023, 6, 10))}, utc()), Period::Season);
        QCOMPARE(period({sample(1, day(1990, 1, 10)), sample(2, day(2023, 6, 10))}, utc()), Period::Year);
        QCOMPARE(periodStart(dayTime(2021, 8, 20), Period::Season, utc()), dayTime(2021, 7, 1, 0));
        QCOMPARE(periodStart(dayTime(2021, 8, 20), Period::Year, utc()), dayTime(2021, 1, 1, 0));
    }

    void eachPeriodGetsItsClearestFaceOldestFirst()
    {
        using namespace ThroughTheYears;
        auto sample = [](qint64 id, double date, double face, bool favourite = false, double x = 0.4) {
            return Sample{id, date, FilmCrop{x, 0.3, face, face * 1.3}, favourite, 1};
        };
        const std::vector<Sample> samples{
            sample(1, day(2021, 3, 1, 0), 0.05), sample(2, day(2021, 3, 5, 0), 0.25), sample(3, day(2021, 3, 9, 0), 0.2, false, 0.0),
            sample(4, day(2021, 1, 9, 0), 0.1),  sample(5, day(2021, 2, 9, 0), 0.1),  sample(6, day(2021, 2, 10, 0), 0.1, true),
        };
        const auto picks = pick(samples, Period::Month, frameLimit, utc());
        QCOMPARE(picks.size(), size_t(3));
        QCOMPARE(picks[0].sample.fileId, qint64(4));
        QCOMPARE(picks[1].sample.fileId, qint64(6));
        QCOMPARE(picks[2].sample.fileId, qint64(2));
        QCOMPARE(picks[0].period, dayTime(2021, 1, 1, 0));
        QCOMPARE(picks[2].period, dayTime(2021, 3, 1, 0));
        const auto all = candidates(samples, Period::Month, frameLimit, 3, utc());
        QList<QList<qint64>> ids;
        for (const auto &group : all) {
            QList<qint64> row;
            for (const auto &p : group)
                row.append(p.sample.fileId);
            ids.append(row);
        }
        QCOMPARE(ids, (QList<QList<qint64>>{{4}, {6, 5}, {2, 3, 1}}));
        QCOMPARE(score(Sample{9, day(2021, 1, 1), std::nullopt}), 0.0);
    }

    void longLivesAreThinnedEvenlyKeepingFirstAndLast()
    {
        using namespace ThroughTheYears;
        std::vector<Sample> samples;
        for (int i = 0; i < 300; ++i) {
            const double date = double(dayTime(2000, 1, 10, 0).addMonths(i).toSecsSinceEpoch());
            samples.push_back(Sample{i, date, FilmCrop{0.4, 0.3, 0.2, 0.26}, false, 1});
        }
        const auto picks = pick(samples, Period::Month, 50, utc());
        QCOMPARE(picks.size(), size_t(50));
        QCOMPARE(picks.front().sample.fileId, qint64(0));
        QCOMPARE(picks.back().sample.fileId, qint64(299));
        for (size_t i = 1; i < picks.size(); ++i)
            QVERIFY(picks[i - 1].period < picks[i].period);
    }

    void theEyesLandLevelOnTheEyeLineAtTheSameDistance()
    {
        using namespace ThroughTheYears;
        const Eyes eyes({300, 400}, {400, 450});
        const Transform transform = alignment(eyes, 1920, 1080);
        const Point left = transform.apply(eyes.left);
        const Point right = transform.apply(eyes.right);
        QVERIFY(near(left.y, right.y, 1e-6));
        QVERIFY(near(std::hypot(right.x - left.x, right.y - left.y), eyeDistance * 1080, 1e-6));
        QVERIFY(near((left.x + right.x) / 2, 960, 1e-6));
        QVERIFY(near((left.y + right.y) / 2, eyeLine.y * 1080, 1e-6));
        QVERIFY(left.x < right.x);
    }

    void eyesAreLeftAndRightAsSeenWhateverTheDetectorCallsThem()
    {
        using namespace ThroughTheYears;
        const Eyes eyes({500, 10}, {100, 12});
        QVERIFY(eyes.left.x == 100 && eyes.right.x == 500);
        const Eyes estimated = Eyes::estimated(FilmCrop{0.25, 0.25, 0.5, 0.5}, 1000, 800);
        QCOMPARE(estimated.left.y, estimated.right.y);
        QVERIFY(near(estimated.middle().x, 500));
    }

    void coverageTellsHowMuchOfTheFrameThePhotoFills()
    {
        using namespace ThroughTheYears;
        const Eyes centred({450, 420}, {550, 420});
        QCOMPARE(coverage(alignment(centred, 500, 500), 1000, 1000, 500, 500), 1.0);
        const Eyes edge({0, 420}, {100, 420});
        QVERIFY(coverage(alignment(edge, 500, 500), 1000, 1000, 500, 500) < 0.8);
    }

    void theTimeLapseHasATitleThenOneCardPerFace()
    {
        using namespace ThroughTheYears;
        const FilmPlan normal = plan(10, Speed::Normal);
        QCOMPARE(normal.segments().size(), size_t(11));
        QVERIFY(normal.segments()[0].duration > hold(Speed::Normal));
        QCOMPARE(normal.segments()[2].transition, crossfade(Speed::Normal));
        QVERIFY(plan(10, Speed::Fast).duration() < normal.duration());
        QVERIFY(plan(10, Speed::Slow).duration() > normal.duration());
    }

    void theAgeIsInMonthsForBabiesAndYearsAfterwards()
    {
        using namespace ThroughTheYears;
        const QDate birthday(2020, 5, 3);
        QCOMPARE(age(dayTime(2020, 11, 3, 0), birthday, utc()), std::optional(Age{std::nullopt, 6}));
        QCOMPARE(age(dayTime(2021, 8, 3, 0), birthday, utc()), std::optional(Age{std::nullopt, 15}));
        QCOMPARE(age(dayTime(2026, 5, 2, 0), birthday, utc()), std::optional(Age{5, std::nullopt}));
        QCOMPARE(age(dayTime(2019, 1, 1, 0), birthday, utc()), std::nullopt);
    }
};

QTEST_GUILESS_MAIN(TestFilms)
#include "test_films.moc"
