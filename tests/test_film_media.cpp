// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Films on this computer (SPEC-2026-11-27 §7.1 → Apple §16.6): the styles' scores as sound, and frames rendered for the
// video export in the film's style. Cases ported from photos-apple: PhotosMediaTests/FilmsR6MediaTests.swift
// (FilmScoreSynthTests, FilmLookFilterTests), FilmExporterTests.swift.

#include "domain/FilmBeat.h"
#include "media/FilmFrameRenderer.h"
#include "media/FilmScoreSynth.h"

#include <QFileInfo>
#include <QTemporaryDir>
#include <QTest>

#include <cmath>

using namespace ncp::domain;
using namespace ncp::media;
using namespace Qt::StringLiterals;

namespace {
QImage solid(double r, double g, double b, QSize size = {64, 48})
{
    QImage image(size, QImage::Format_RGB32);
    image.fill(QColor::fromRgbF(float(r), float(g), float(b)));
    return image;
}

QColor average(const QImage &image, const QRect &rect)
{
    double r = 0, g = 0, b = 0;
    int n = 0;
    for (int y = rect.top(); y <= rect.bottom(); ++y) {
        for (int x = rect.left(); x <= rect.right(); ++x) {
            const QRgb p = image.pixel(x, y);
            r += qRed(p);
            g += qGreen(p);
            b += qBlue(p);
            ++n;
        }
    }
    return QColor(int(r / n), int(g / n), int(b / n));
}

std::vector<FilmShot> twoShots()
{
    std::vector<FilmShot> shots;
    for (int i = 0; i < 2; ++i) {
        FilmShot shot;
        shot.fileId = i + 1;
        shot.date = 1'700'000'000 + double(i) * 60;
        shots.push_back(shot);
    }
    return shots;
}
} // namespace

class TestFilmMedia : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void aScoreBecomesALoopOfCleanSound()
    {
        const FilmScore score(FilmMood::Ambient);
        const auto sound = FilmScoreSynth::render(score);
        QCOMPARE(qsizetype(sound.left.size()), qsizetype(std::llround(score.length() * FilmScoreSynth::sampleRate)));
        QCOMPARE(sound.left.size(), sound.right.size());
        float peak = 0;
        double sum = 0;
        for (size_t i = 0; i < sound.left.size(); ++i) {
            QVERIFY(std::isfinite(sound.left[i]) && std::isfinite(sound.right[i]));
            peak = std::max({peak, std::abs(sound.left[i]), std::abs(sound.right[i])});
            sum += double(sound.left[i]) * sound.left[i];
        }
        QVERIFY2(peak > 0.5f && peak <= 0.8f, qPrintable(QString::number(peak)));
        QVERIFY(std::sqrt(sum / double(sound.left.size())) > 0.02);
        QVERIFY(std::abs(sound.left.back() - sound.left.front()) < 0.1f);
    }

    void everyComputerMakesTheSameMusic()
    {
        QVERIFY(FilmScoreSynth::render(FilmScore(FilmMood::Upbeat)).left == FilmScoreSynth::render(FilmScore(FilmMood::Upbeat)).left);
    }

    void theScoreIsWrittenOnceAsAFile()
    {
        QTemporaryDir folder;
        const QString path = FilmScoreSynth::file(FilmMood::Nostalgic, folder.path());
        QVERIFY(!path.isEmpty());
        const QDateTime made = QFileInfo(path).lastModified();
        QCOMPARE(FilmScoreSynth::file(FilmMood::Nostalgic, folder.path()), path);
        QCOMPARE(QFileInfo(path).lastModified(), made);
        double rate = 0;
        const auto sound = FilmScoreSynth::readWav(path, &rate);
        QCOMPARE(rate, FilmScoreSynth::sampleRate);
        QVERIFY(std::abs(double(sound.left.size()) / rate - FilmScore(FilmMood::Nostalgic).length()) < 0.01);
        // Its beat is what the film is cut to (when one is found in such a calm piece).
        std::vector<float> mono;
        const int step = int(rate / BeatDetection::analysisSampleRate);
        for (size_t i = 0; i < sound.left.size(); i += size_t(std::max(1, step)))
            mono.push_back((sound.left[i] + sound.right[i]) / 2);
        if (const auto rhythm = BeatDetection::rhythm(mono, rate / std::max(1, step))) {
            const double tempo = FilmScore::tempoOf(FilmMood::Nostalgic);
            QVERIFY2(std::abs(rhythm->tempo() - tempo) < 3 || std::abs(rhythm->tempo() - 2 * tempo) < 6,
                     qPrintable(QString::number(rhythm->tempo())));
        }
    }

    void theSoundTrackLoopsTheScoreAndFadesInAndOut()
    {
        QTemporaryDir folder;
        const QString path = FilmScoreSynth::file(FilmMood::Upbeat, folder.path());
        const double loop = FilmScore(FilmMood::Upbeat).length();
        const double duration = loop * 1.5;
        const QByteArray track = FilmScoreSynth::soundtrack(path, duration, 48'000, 2.0);
        QCOMPARE(track.size(), qsizetype(std::ceil(duration * 48'000)) * 4);
        const auto *samples = reinterpret_cast<const qint16 *>(track.constData());
        const qsizetype frames = track.size() / 4;
        auto loudness = [&](double from, double to) {
            double sum = 0;
            qsizetype n = 0;
            for (auto i = qsizetype(from * 48'000); i < qsizetype(to * 48'000) && i < frames; ++i, ++n)
                sum += std::abs(double(samples[i * 2]));
            return n > 0 ? sum / double(n) : 0;
        };
        // Silent at the very start and end, music in the middle and after the loop's end (it loops).
        QVERIFY(std::abs(samples[0]) < 50);
        QVERIFY(std::abs(samples[(frames - 1) * 2]) < 50);
        QVERIFY(loudness(loop * 0.4, loop * 0.6) > 300);
        QVERIFY(loudness(loop * 1.1, loop * 1.3) > 300);
        QVERIFY(FilmScoreSynth::soundtrack(u"/nonexistent.wav"_s, 2, 48'000, 1).count('\0') == 2 * 48'000 * 4);
    }

    void picturesAreGradedAsTheLookSays()
    {
        for (const FilmStyle style : {FilmStyle::BlackAndWhite, FilmStyle::SuperEight, FilmStyle::Upbeat, FilmStyle::Calm}) {
            const QImage picture = solid(0.7, 0.4, 0.2);
            const QColor input = picture.pixelColor(0, 0);
            const QColor got = FilmFrameRenderer::graded(picture, FilmStyles::look(style)).pixelColor(3, 3);
            const auto want = FilmStyles::look(style).graded({input.redF(), input.greenF(), input.blueF()});
            QVERIFY2(std::abs(got.redF() - want.r) < 0.01 && std::abs(got.greenF() - want.g) < 0.01 && std::abs(got.blueF() - want.b) < 0.01,
                     qPrintable(FilmStyles::name(style)));
        }
        const QImage grey = solid(0.5, 0.5, 0.5);
        QCOMPARE(FilmFrameRenderer::graded(grey, FilmLook{}), grey);
    }

    void theHomeMovieFrameKeepsItsSizeWithGrainAndVignette()
    {
        FilmPlan::Options options;
        options.style = FilmStyle::SuperEight;
        options.rhythm = FilmStyles::steadyRhythm(FilmStyle::SuperEight);
        FilmFrameRenderer::Input input;
        input.plan = FilmPlan::memory(twoShots(), options);
        input.size = QSize(320, 180);
        input.look = FilmStyles::look(FilmStyle::SuperEight);
        input.picture = [](int) { return solid(0.6, 0.6, 0.6, {400, 300}); };
        FilmFrameRenderer renderer(input);
        const QImage frame = renderer.render(input.plan.segments()[1].start + 1.2);
        QCOMPARE(frame.size(), QSize(320, 180));
        QVERIFY(average(frame, QRect(0, 0, 8, 8)).red() < average(frame, QRect(156, 86, 8, 8)).red());
    }

    void aFilmIsRenderedInItsStyle()
    {
        FilmPlan::Options options;
        options.style = FilmStyle::BlackAndWhite;
        options.rhythm = FilmStyles::steadyRhythm(FilmStyle::BlackAndWhite);
        FilmFrameRenderer::Input input;
        input.plan = FilmPlan::memory(twoShots(), options);
        input.size = QSize(160, 90);
        input.look = FilmStyles::look(FilmStyle::BlackAndWhite);
        input.picture = [](int shot) { return shot == 0 ? solid(0.9, 0.1, 0.1) : solid(0.1, 0.1, 0.9); };
        FilmFrameRenderer renderer(input);
        const QColor got = average(renderer.render(input.plan.segments()[1].start + 1), QRect(76, 41, 8, 8));
        // A red picture in black and white: grey.
        QVERIFY2(std::abs(got.redF() - got.greenF()) < 0.06 && std::abs(got.greenF() - got.blueF()) < 0.06,
                 qPrintable(got.name()));
    }

    void theTitleCardShowsTheTitleOverTheCoverAndTheFilmStartsFromBlack()
    {
        FilmFrameRenderer::Input input;
        input.plan = FilmPlan::memory(twoShots());
        input.size = QSize(480, 270);
        input.title = u"Lisbon & Porto"_s;
        input.subtitle = u"May 2025"_s;
        input.picture = [](int) { return solid(0.2, 0.3, 0.4); };
        FilmFrameRenderer renderer(input);
        // Black at the very start (the fade in), the cover with white type a moment later.
        QCOMPARE(average(renderer.render(0), QRect(0, 0, 480, 270)), QColor(Qt::black));
        const QImage title = renderer.render(1.0);
        int white = 0;
        for (int y = 0; y < title.height(); ++y) {
            for (int x = 0; x < title.width(); ++x)
                white += qGray(title.pixel(x, y)) > 230 ? 1 : 0;
        }
        QVERIFY2(white > 200, qPrintable(QString::number(white)));
        // Away from the text: the cover photo.
        const QColor corner = average(title, QRect(2, 2, 6, 6));
        QVERIFY(corner.blue() > corner.red());
    }

    void flightsAreDrawnOverANightBlueGridWithACaption()
    {
        QCOMPARE(FilmFrameRenderer::flightCaption(u"Lisbon"_s, u"Porto"_s), u"Lisbon to Porto"_s);
        QCOMPARE(FilmFrameRenderer::flightCaption({}, u"Porto"_s), u"Porto"_s);
        QCOMPARE(FilmFrameRenderer::flightCaption({}, {}), u"On the way"_s);
        std::vector<FilmShot> shots;
        for (int i = 0; i < 4; ++i) {
            FilmShot shot;
            shot.fileId = i + 1;
            shot.date = 1'700'000'000 + double(i) * 90'000;
            GeoPoint where;
            where.latitude = i < 2 ? 38.72 : 41.15;
            where.longitude = i < 2 ? -9.14 : -8.61;
            shot.location = where;
            shot.place = i < 2 ? u"Lisbon"_s : u"Porto"_s;
            shots.push_back(shot);
        }
        FilmPlan::Options options;
        options.flights = true;
        FilmFrameRenderer::Input input;
        input.plan = FilmPlan::memory(shots, options);
        input.size = QSize(320, 180);
        input.picture = [](int) { return solid(0.5, 0.5, 0.5); };
        const auto it = std::find_if(input.plan.segments().begin(), input.plan.segments().end(),
                                     [](const FilmSegment &s) { return s.kind == FilmSegment::Kind::Flight; });
        QVERIFY(it != input.plan.segments().end());
        FilmFrameRenderer renderer(input);
        const QImage frame = renderer.render(it->start + it->duration * 0.6);
        const QColor corner = average(frame, QRect(0, 0, 10, 10));
        QVERIFY(corner.blue() > corner.red());
    }
};

QTEST_MAIN(TestFilmMedia)
#include "test_film_media.moc"
