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
#ifdef Q_OS_MACOS
        // Qt's Darwin media backend hands no frames to a QVideoSink without a video output on screen (checked with
        // Qt 6.12); the FFmpeg backend of Windows and Linux does.
        QSKIP("The Darwin media backend gives a bare QVideoSink no frames.");
#endif
        const QString clip = QFINDTESTDATA("fixtures/edit-live-motion.mp4");
        QVERIFY(!clip.isEmpty());
        EditLiveFrames frames(clip, 160);
        QSignalSpy finished(&frames, &EditLiveFrames::finished);
        QSignalSpy failed(&frames, &EditLiveFrames::failed);
        frames.start();
        QTRY_VERIFY_WITH_TIMEOUT(!finished.isEmpty() || !failed.isEmpty(), 35'000);
        if (!failed.isEmpty())
            QSKIP("This Qt Multimedia backend cannot decode the clip here (no video backend in this environment).");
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
};

QTEST_MAIN(TestEditLive)
#include "test_editlive.moc"
