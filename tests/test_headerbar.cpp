// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "domain/HeaderBarLayout.h"

#include <QTest>

using namespace Qt::StringLiterals;
using ncp::domain::HeaderBarButtons;
using ncp::domain::parseButtonLayout;

class TestHeaderBar : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void layouts_data()
    {
        QTest::addColumn<QString>("layout");
        QTest::addColumn<QStringList>("start");
        QTest::addColumn<QStringList>("end");

        QTest::newRow("GNOME default") << u"appmenu:close"_s << QStringList() << QStringList{u"close"_s};
        QTest::newRow("all three at the end") << u"appmenu:minimize,maximize,close"_s << QStringList()
                                              << QStringList{u"minimize"_s, u"maximize"_s, u"close"_s};
        QTest::newRow("left, as on macOS") << u"close,minimize,maximize:"_s
                                           << QStringList{u"close"_s, u"minimize"_s, u"maximize"_s} << QStringList();
        QTest::newRow("both sides") << u"close:appmenu,maximize"_s << QStringList{u"close"_s} << QStringList{u"maximize"_s};
        QTest::newRow("gsettings quoting") << u"'appmenu:minimize,close'\n"_s << QStringList()
                                           << QStringList{u"minimize"_s, u"close"_s};
        QTest::newRow("unknown entries and spaces") << u" icon , spacer :menu, Close "_s << QStringList() << QStringList{u"close"_s};
        QTest::newRow("no colon: all at the start") << u"close,minimize"_s << QStringList{u"close"_s, u"minimize"_s}
                                                    << QStringList();
        QTest::newRow("repeated button") << u"close:close,maximize"_s << QStringList{u"close"_s} << QStringList{u"maximize"_s};
        QTest::newRow("no buttons at all") << u"appmenu:"_s << QStringList() << QStringList();
        QTest::newRow("empty: default") << u""_s << QStringList() << QStringList{u"close"_s};
        QTest::newRow("empty quotes: default") << u"''"_s << QStringList() << QStringList{u"close"_s};
    }

    void layouts()
    {
        QFETCH(QString, layout);
        QFETCH(QStringList, start);
        QFETCH(QStringList, end);
        const HeaderBarButtons buttons = parseButtonLayout(layout);
        QCOMPARE(buttons.start, start);
        QCOMPARE(buttons.end, end);
    }
};

QTEST_GUILESS_MAIN(TestHeaderBar)
#include "test_headerbar.moc"
