// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// media-finish: own music of memory films (decoding, the beat it is cut to) and the sound of exports (music looped,
// the videos' own sound at their places, fades).

#include "domain/FilmBeat.h"
#include "domain/FilmPlan.h"
#include "media/FilmAudio.h"

#include <QTest>

#include <cmath>

using namespace Qt::StringLiterals;
using namespace ncp;
using namespace ncp::media;

class TestFilmAudio : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void decodeMusic()
    {
        // 20 s of clicks at 100 beats a minute, the first at 0.25 s (AAC in M4A).
        QString error;
        const auto mono = FilmAudio::decode(QFINDTESTDATA("fixtures/film-click-100.m4a"), 11'025, 1, 0, &error);
        if (mono.isEmpty() && error.contains(u"backend"_s, Qt::CaseInsensitive)) {
            // win-verify: NCP_REQUIRE_MEDIA_BACKEND=1 (the Windows CI) turns the skip into a failure.
            if (qEnvironmentVariableIntValue("NCP_REQUIRE_MEDIA_BACKEND") == 1)
                QFAIL("No audio decoder in this environment.");
            QSKIP("No audio decoder in this environment.");
        }
        QVERIFY2(!mono.isEmpty(), qPrintable(error));
        QCOMPARE(mono.rate, 11'025);
        QCOMPARE(mono.channels, 1);
        QVERIFY2(std::abs(mono.seconds() - 20) < 0.2, qPrintable(QString::number(mono.seconds())));

        const auto stereo = FilmAudio::decode(QFINDTESTDATA("fixtures/film-click-100.m4a"), 48'000, 2, 5);
        QCOMPARE(stereo.channels, 2);
        QVERIFY(std::abs(stereo.seconds() - 5) < 0.05); // at most `maxSeconds`

        // A video without a sound track: nothing.
        QVERIFY(FilmAudio::decode(QFINDTESTDATA("fixtures/poster-dark-start.mp4"), 48'000, 2).isEmpty());
        QVERIFY(FilmAudio::decode(u"/nonexistent.mp3"_s, 48'000, 2).isEmpty());
    }

    void beatOfOwnMusic()
    {
        const auto mono = FilmAudio::decode(QFINDTESTDATA("fixtures/film-click-100.m4a"), int(domain::BeatDetection::analysisSampleRate), 1,
                                            domain::BeatDetection::analysedSeconds);
        if (mono.isEmpty()) {
            // win-verify: NCP_REQUIRE_MEDIA_BACKEND=1 (the Windows CI) turns the skip into a failure.
            if (qEnvironmentVariableIntValue("NCP_REQUIRE_MEDIA_BACKEND") == 1)
                QFAIL("No audio decoder in this environment.");
            QSKIP("No audio decoder in this environment.");
        }
        const auto rhythm = domain::BeatDetection::rhythm(mono.samples, mono.rate);
        QVERIFY(rhythm);
        QVERIFY(rhythm->isMusical);
        QVERIFY2(std::abs(rhythm->tempo() - 100) < 2, qPrintable(QString::number(rhythm->tempo())));
        // The grid sits on the clicks (a quarter second after each 0.6 s, give or take a window).
        const double offset = std::fmod(rhythm->phase, rhythm->beat);
        QVERIFY2(std::abs(offset - 0.25) < 0.05, qPrintable(QString::number(offset)));

        // Cut to that beat: every cut between pictures lands on a beat of the music.
        std::vector<domain::FilmShot> shots;
        for (int i = 0; i < 8; ++i)
            shots.push_back({1000 + i, domain::FilmShot::Kind::Photo, 0, 1.5, 1'600'000'000.0 + i * 600});
        domain::FilmPlan::Options options;
        options.rhythm = *rhythm;
        const auto plan = domain::FilmPlan::memory(shots, options);
        int cuts = 0;
        for (const auto &segment : plan.segments()) {
            if (segment.kind != domain::FilmSegment::Kind::Shot || segment.start <= 0)
                continue;
            const double beats = (segment.start - rhythm->phase) / rhythm->beat;
            QVERIFY2(std::abs(beats - std::round(beats)) < 0.01, qPrintable(QString::number(segment.start)));
            ++cuts;
        }
        QVERIFY(cuts >= 6);
    }

    void flightPastAPictureWithoutPlace()
    {
        // A trip: Prague, a video without a place (the server reads no GPS from videos), then Vienna. The flight from
        // Prague to Vienna still comes (testdata: "Vienna & Prague" had none).
        std::vector<domain::FilmShot> shots;
        const domain::GeoPoint prague{50.087, 14.421}, vienna{48.208, 16.373};
        for (int i = 0; i < 4; ++i)
            shots.push_back({100 + i, domain::FilmShot::Kind::Photo, 0, 1.5, 1'549'130'000.0 + i * 600, false, prague, u"Prague"_s});
        shots.push_back({200, domain::FilmShot::Kind::Video, 6, 16.0 / 9, 1'549'460'000.0});
        for (int i = 0; i < 4; ++i)
            shots.push_back({300 + i, domain::FilmShot::Kind::Photo, 0, 1.5, 1'549'470'000.0 + i * 600, false, vienna, u"Vienna"_s});
        domain::FilmPlan::Options options;
        options.flights = true;
        const auto plan = domain::FilmPlan::memory(shots, options);
        int flights = 0;
        for (const auto &segment : plan.segments()) {
            if (segment.kind != domain::FilmSegment::Kind::Flight)
                continue;
            ++flights;
            QCOMPARE(segment.fromName, u"Prague"_s);
            QCOMPARE(segment.toName, u"Vienna"_s);
            QVERIFY(std::abs(segment.to.latitude - vienna.latitude) < 0.01);
        }
        QCOMPARE(flights, 1);
    }

    void convert()
    {
        FilmAudio::Pcm mono{{0.0f, 1.0f, 0.0f, -1.0f}, 4, 1};
        const auto up = FilmAudio::convert(mono, 8, 2);
        QCOMPARE(up.channels, 2);
        QCOMPARE(up.frames(), qsizetype(8));
        QCOMPARE(up.samples[2], 0.5f); // halfway between 0 and 1, both channels
        QCOMPARE(up.samples[3], 0.5f);
        FilmAudio::Pcm stereo{{1.0f, 0.0f, 1.0f, 0.0f}, 2, 2};
        QCOMPARE(FilmAudio::convert(stereo, 2, 1).samples, (std::vector<float>{0.5f, 0.5f}));
    }

    void loopAndPlace()
    {
        // One second of music fills 2.5 s by starting over.
        FilmAudio::Pcm music{{0.1f, 0.2f, 0.3f, 0.4f}, 2, 2};
        const auto looped = FilmAudio::loop(music, 2.5);
        QCOMPARE(looped.size(), size_t(5 * 2));
        QCOMPARE(looped[4], 0.1f);
        QCOMPARE(looped[9], 0.2f);

        // A clip's sound goes in at its segment's start, never longer than its segment.
        std::vector<float> mix(size_t(10 * 2), 0.0f);
        FilmAudio::Pcm clip{std::vector<float>(size_t(8 * 2), 0.5f), 2, 2};
        FilmAudio::place(mix, 2, clip, 1.0, 1.5); // frames 2, 3, 4
        QCOMPARE(mix[3], 0.0f);
        QCOMPARE(mix[4], 0.5f);
        QCOMPARE(mix[9], 0.5f);
        QCOMPARE(mix[10], 0.0f);
        // Past the end of the film: cut off.
        FilmAudio::place(mix, 2, clip, 4.5, 10);
        QCOMPARE(mix[19], 0.5f);
    }

    void fadesAndClipping()
    {
        const int rate = 100;
        std::vector<float> mix(size_t(rate * 10 * 2), 2.0f); // too loud: clipped at full scale
        const QByteArray bytes = FilmAudio::toInt16(mix, rate, FilmAudio::fadeIn, FilmAudio::fadeOut(10));
        QCOMPARE(bytes.size(), qsizetype(rate * 10 * 4));
        const auto *samples = reinterpret_cast<const qint16 *>(bytes.constData());
        QCOMPARE(samples[0], qint16(0)); // fades in from silence
        QCOMPARE(samples[rate * 5 * 2], qint16(32767));
        QVERIFY(samples[(rate * 10 - 1) * 2] < 2000); // and out to (nearly) silence
        QCOMPARE(FilmAudio::fadeOut(30), 2.5);
        QCOMPARE(FilmAudio::fadeOut(3), 1.0);
    }
};

QTEST_MAIN(TestFilmAudio)
#include "test_film_audio.moc"
