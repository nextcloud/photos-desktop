// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "domain/Timeline.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QTest>
#include <QTimeZone>

using namespace ncp::domain;

static double utc(int y, int m, int d, int h = 12)
{
    return double(QDateTime(QDate(y, m, d), QTime(h, 0), QTimeZone::UTC).toSecsSinceEpoch());
}

class TestTimeline : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void groupsByMonthAndDay()
    {
        // Newest first.
        const std::vector<double> stamps{utc(2026, 3, 5, 18), utc(2026, 3, 5, 9), utc(2026, 3, 1), utc(2026, 2, 28), utc(2025, 12, 31)};
        const auto months = Timeline::group(stamps, [](double) { return 0; });
        QCOMPARE(months.size(), size_t(3));
        QCOMPARE(months[0].id, 202603);
        QCOMPARE(months[0].days.size(), size_t(2));
        QCOMPARE(months[0].days[0].range, (Range{0, 2}));
        QCOMPARE(months[0].days[1].id, 20260301);
        QCOMPARE(months[2].year(), 2025);

        const auto days = Timeline::sections(months, Granularity::Day);
        QCOMPARE(days.size(), size_t(4));
        QVERIFY(days[0].startsMonth);
        QVERIFY(!days[1].startsMonth);
        const auto years = Timeline::sections(months, Granularity::Year);
        QCOMPARE(years.size(), size_t(2));
        QCOMPARE(years[0].range, (Range{0, 4}));
        QCOMPARE(Timeline::years(months).size(), size_t(2));
    }

    void timeZoneDecidesTheDay()
    {
        // 23:30 UTC is the next day in UTC+2.
        const std::vector<double> stamps{utc(2026, 6, 1, 23) + 1800};
        QCOMPARE(Timeline::group(stamps, [](double) { return 0; })[0].days[0].id, 20260601);
        QCOMPARE(Timeline::group(stamps, [](double) { return 7200; })[0].days[0].id, 20260602);
    }

    void layout()
    {
        const std::vector<double> stamps{utc(2026, 3, 5), utc(2026, 3, 5), utc(2026, 3, 5), utc(2026, 3, 4), utc(2026, 3, 4)};
        const auto sections = Timeline::sections(Timeline::group(stamps, [](double) { return 0; }), Granularity::Day);
        GridLayout layout;
        layout.update(sections, 5, 302, 2, 2, 40, true);
        QCOMPARE(layout.cellSize(), 150.0);
        // Section 1: header 0–40, rows at 40 and 192; section 2 starts after a spacing.
        QCOMPARE(layout.rectForItem(0), QRectF(0, 40, 150, 150));
        QCOMPARE(layout.rectForItem(1), QRectF(152, 40, 150, 150));
        QCOMPARE(layout.rectForItem(2), QRectF(0, 192, 150, 150));
        QCOMPARE(layout.rectForItem(3).top(), 342.0 + 2 + 40);
        QCOMPARE(layout.itemAt(160, 50), 1);
        QCOMPARE(layout.itemAt(160, 200), -1); // the empty cell beside item 2
        QCOMPARE(layout.itemAt(10, 20), -1);   // a header
        QCOMPARE(layout.itemsIn(0, 100), (Range{0, 2}));
        QCOMPARE(layout.headersIn(0, 400).size(), size_t(2));
        QCOMPARE(layout.itemBelow(1), 2);
        QCOMPARE(layout.itemBelow(2), 3);
        QCOMPARE(layout.itemAbove(3), 2);
        QCOMPARE(layout.contentHeight(), 384.0 + 150);
    }

    void previewBuckets()
    {
        QCOMPARE(previewBucket(60), 64);
        QCOMPARE(previewBucket(200), 256);
        QCOMPARE(previewBucket(330), 1024);
        QCOMPARE(previewBucket(2000), 4096);
    }

    void zoomLevels()
    {
        QVERIFY(LibraryZoom::columns(0, 1200) < LibraryZoom::columns(9, 1200));
        QVERIFY(LibraryZoom::granularity(LibraryZoom::defaultLevel()) == Granularity::Day);
        QVERIFY(LibraryZoom::granularity(9) == Granularity::Year);
    }

    void dayHeadersFollowTheLocale()
    {
        // Monday, 3 March 2025, seen later that year: the weekday and the day in the language's order and punctuation.
        const QDate date(2025, 3, 3);
        const QDate today(2025, 11, 24);
        const QLocale before;
        QLocale::setDefault(QLocale(QLocale::German, QLocale::Germany));
        QCOMPARE(HeaderLabel::day(date, today), QStringLiteral("Montag, 3. März"));
        QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates));
        QCOMPARE(HeaderLabel::day(date, today), QStringLiteral("Monday, March 3"));
        QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedKingdom));
        QCOMPARE(HeaderLabel::day(date, today), QStringLiteral("Monday, 3 March"));
        QLocale::setDefault(before);
    }

    void largeLibraryPerformance()
    {
        // SPEC §12: grouping and laying out 100 000 items stays far below a frame budget on the reference PCs.
        std::vector<double> stamps;
        stamps.reserve(100'000);
        double t = utc(2026, 1, 1);
        for (int i = 0; i < 100'000; ++i) {
            stamps.push_back(t);
            t -= 3600 * (1 + i % 7);
        }
        QElapsedTimer timer;
        timer.start();
        const auto months = Timeline::group(stamps);
        GridLayout layout;
        layout.update(Timeline::sections(months, Granularity::Day), int(stamps.size()), 1600, 8, 2, 44, true);
        const auto elapsed = timer.elapsed();
        qInfo() << "100k items grouped and laid out in" << elapsed << "ms";
        QVERIFY(elapsed < 500);
        QVERIFY(layout.contentHeight() > 0);
    }
};

QTEST_GUILESS_MAIN(TestTimeline)
#include "test_timeline.moc"
