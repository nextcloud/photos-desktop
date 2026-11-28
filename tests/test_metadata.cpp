// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "domain/MetadataEdit.h"

#include <QTest>

using namespace ncp::domain::MetadataEdit;
using namespace Qt::StringLiterals;

class TestMetadata : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void shift()
    {
        const auto times = newTimes({{1, 1000}, {2, 5000}}, {DateChange::Mode::Shift, -3600, 0});
        QCOMPARE(times.value(1), -2600.0);
        QCOMPARE(times.value(2), 1400.0);
    }

    void setFirstKeepsIntervals()
    {
        DateChange change;
        change.mode = DateChange::Mode::SetFirst;
        change.firstTo = 100000;
        // The earliest photo (id 2) gets the time; the others keep their distance to it.
        const auto times = newTimes({{1, 5000.4}, {2, 1000}, {3, 1060}}, change);
        QCOMPARE(times.value(2), 100000.0);
        QCOMPARE(times.value(3), 100060.0);
        QCOMPARE(times.value(1), 104000.0); // whole seconds
        QVERIFY(newTimes({}, change).isEmpty());
    }

    void positions()
    {
        QVERIFY(isValidPosition(90, -180));
        QVERIFY(!isValidPosition(90.1, 0));
        QVERIFY(!isValidPosition(0, 181));
        QVERIFY(!isValidPosition(qQNaN(), 0));
        auto p = parsePosition(u"48.8584, 2.2945"_s);
        QVERIFY(p);
        QCOMPARE(p->first, 48.8584);
        QCOMPARE(p->second, 2.2945);
        p = parsePosition(u"-33.8568 151.2153"_s);
        QVERIFY(p);
        QCOMPARE(p->first, -33.8568);
        p = parsePosition(u"38.72,-9.14"_s);
        QVERIFY(p);
        QCOMPARE(p->second, -9.14);
        p = parsePosition(u"48°51'30\"N 2°17'40\"E"_s);
        QVERIFY(p);
        QVERIFY(qAbs(p->first - 48.858333) < 1e-5);
        QVERIFY(qAbs(p->second - 2.294444) < 1e-5);
        p = parsePosition(u"33°52'S 151°12'E"_s);
        QVERIFY(p);
        QVERIFY(p->first < 0);
        QVERIFY(!parsePosition(u"Paris"_s));
        QVERIFY(!parsePosition(u"95, 10"_s));
        QVERIFY(!parsePosition(u""_s));
    }
};

QTEST_GUILESS_MAIN(TestMetadata)
#include "test_metadata.moc"
