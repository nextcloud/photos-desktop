// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The long exposure of a Live Photo (EditLiveFrames): a two-second clip of a white square moving right over black is
// averaged into one still — the square's path becomes a grey streak, what it never crossed stays black.

#include "ui/EditLiveFrames.h"

#include <QSignalSpy>
#include <QTest>

using ncp::ui::EditLiveFrames;

class TestEditLive : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void longExposureAveragesTheMotion()
    {
        // Qt's Darwin media backend hands no frames to a QVideoSink without a video output on screen (checked with
        // Qt 6.12), so the Mac reads the motion with AVFoundation (testdata); the FFmpeg backend of Windows and Linux
        // plays it into the sink.
        const QString clip = QFINDTESTDATA("fixtures/edit-live-motion.mp4");
        QVERIFY(!clip.isEmpty());
        EditLiveFrames frames(clip, 160);
        QSignalSpy finished(&frames, &EditLiveFrames::finished);
        QSignalSpy failed(&frames, &EditLiveFrames::failed);
        frames.start();
        QTRY_VERIFY_WITH_TIMEOUT(!finished.isEmpty() || !failed.isEmpty(), 35'000);
        if (!failed.isEmpty()) {
            // win-verify: NCP_REQUIRE_MEDIA_BACKEND=1 (the Windows CI) turns the skip into a failure.
            if (qEnvironmentVariableIntValue("NCP_REQUIRE_MEDIA_BACKEND") == 1)
                QFAIL("This Qt Multimedia backend cannot decode the clip here (no video backend in this environment).");
            QSKIP("This Qt Multimedia backend cannot decode the clip here (no video backend in this environment).");
        }
        const QImage still = finished.first().first().value<QImage>();
        QCOMPARE(still.size(), QSize(160, 120));
        const auto grey = [&](int x, int y) { return qGray(still.pixel(x, y)); };
        // Above the path: black. On the path, away from the start: a streak, neither black nor white.
        QVERIFY(grey(80, 10) < 20);
        QVERIFY(grey(80, 60) > 15);
        QVERIFY(grey(80, 60) < 200);
        // The streak is even along the path (every sample time counted once).
        QVERIFY(std::abs(grey(50, 60) - grey(90, 60)) < 40);
    }

    // testdata: the sample times are spread over the motion; frames between them do not count, a frame reached by
    // several (a short clip) counts for each.
    void closingDuringTheCalculationIsSafe()
    {
        // The editor closes while the frames are still being added up (on the Mac on a worker thread): nothing may
        // touch the closed calculation afterwards.
        const QString clip = QFINDTESTDATA("fixtures/edit-live-motion.mp4");
        QVERIFY(!clip.isEmpty());
        for (int i = 0; i < 5; ++i) {
            auto *frames = new EditLiveFrames(clip, 160);
            frames->start();
            QTest::qWait(i * 20);
            delete frames;
        }
        QTest::qWait(1500);
        QVERIFY(true);
    }

    void sampleWeights()
    {
        // 90 frames at 30 fps over 3 s, 48 sample times every 62.5 ms.
        std::vector<double> times;
        for (int i = 0; i < 90; ++i)
            times.push_back(i * 1000.0 / 30);
        const auto weights = EditLiveFrames::sampleWeights(times, 3000);
        QCOMPARE(weights.size(), size_t(90));
        int total = 0;
        for (const int w : weights)
            total += w;
        QCOMPARE(total, 48);
        QCOMPARE(weights[0], 1); // the first sample at 0
        QCOMPARE(weights[1], 0); // 33 ms: before the second sample (62.5 ms)
        QCOMPARE(weights[2], 1); // 67 ms
        // Three frames over one second: each counts for the sample times it reaches.
        const auto few = EditLiveFrames::sampleWeights({0, 500, 1000}, 1500, 6);
        QCOMPARE(few, (std::vector<int>{1, 2, 2}));
    }
};

QTEST_MAIN(TestEditLive)
#include "test_editlive.moc"
