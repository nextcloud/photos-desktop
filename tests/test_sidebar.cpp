// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// d8-quality: the editable sidebar (SPEC §6.3, Apple §19.1).

#include "domain/SidebarLayout.h"

#include <QTest>

using namespace Qt::StringLiterals;
using ncp::domain::SidebarLayout;

class TestSidebar : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void defaultsAreTheSlimSidebar()
    {
        const auto layout = SidebarLayout::defaults();
        QCOMPARE(layout.pinned.first(), u"library"_s);
        QVERIFY(layout.utilities.contains(u"folders"_s));
        QVERIFY(layout.isDefault());
        QCOMPARE(SidebarLayout::fromJson({}), layout);
        QCOMPARE(SidebarLayout::fromJson(layout.toJson()), layout);
    }

    void pinUnpinAndLibraryStays()
    {
        auto layout = SidebarLayout::defaults();
        QVERIFY(layout.unpin(u"travel"_s));
        QCOMPARE(layout.utilities.first(), u"travel"_s);
        QVERIFY(!layout.pinned.contains(u"travel"_s));
        QVERIFY(layout.pin(u"folders"_s));
        QCOMPARE(layout.pinned.last(), u"folders"_s);
        QVERIFY(!layout.unpin(u"library"_s));
        QVERIFY(!layout.setHidden(u"library"_s, true));
        QVERIFY(!layout.isDefault());
        QVERIFY(!layout.pin(u"nonsense"_s));
    }

    void moveWithinTheGroup()
    {
        auto layout = SidebarLayout::defaults();
        QVERIFY(layout.move(u"memories"_s, -1));
        QCOMPARE(layout.pinned.mid(0, 3), (QStringList{u"library"_s, u"memories"_s, u"favorites"_s}));
        QVERIFY(!layout.move(u"memories"_s, -1)); // never above Library
        QVERIFY(!layout.move(u"library"_s, 1));
        QVERIFY(!layout.move(u"backup"_s, 1)); // last of Utilities
        QVERIFY(layout.move(u"folders"_s, 1));
        QCOMPARE(layout.utilities.mid(0, 2), (QStringList{u"tags"_s, u"folders"_s}));
        QVERIFY(layout.moveBefore(u"family"_s, u"favorites"_s));
        QCOMPARE(layout.pinned.indexOf(u"family"_s) + 1, layout.pinned.indexOf(u"favorites"_s));
        QVERIFY(!layout.moveBefore(u"family"_s, u"library"_s));
        QVERIFY(!layout.moveBefore(u"family"_s, u"folders"_s)); // another group
    }

    void hiddenRowsAndAlbums()
    {
        auto layout = SidebarLayout::defaults();
        QVERIFY(layout.setHidden(u"stickers"_s, true));
        QVERIFY(layout.setHidden(u"shared"_s, true));
        QVERIFY(!layout.setHidden(u"stickers"_s, true));
        layout.pinAlbum(u"a1"_s);
        layout.pinAlbum(u"a2"_s);
        layout.pinAlbum(u"a1"_s);
        QCOMPARE(layout.pinnedAlbums, (QStringList{u"a1"_s, u"a2"_s}));
        const auto again = SidebarLayout::fromJson(layout.toJson());
        QCOMPARE(again, layout);
        layout.unpinAlbum(u"a1"_s);
        QCOMPARE(layout.pinnedAlbums, QStringList{u"a2"_s});
    }

    void storedLayoutsGainNewRowsAndLoseUnknownOnes()
    {
        // A layout stored by an older version: no "family", an unknown row, Library missing.
        const QJsonObject json = QJsonObject::fromVariantMap(
            {{u"pinned"_s, QStringList{u"places"_s, u"favorites"_s, u"gone"_s, u"prompts"_s}},
             {u"utilities"_s, QStringList{u"backup"_s, u"memories"_s, u"folders"_s}},
             {u"hidden"_s, QStringList{u"library"_s, u"tags"_s}}});
        const auto layout = SidebarLayout::fromJson(json);
        QCOMPARE(layout.pinned.first(), u"library"_s);
        QVERIFY(!layout.pinned.contains(u"gone"_s));
        QVERIFY(layout.utilities.contains(u"memories"_s));
        QVERIFY(!layout.pinned.contains(u"memories"_s));
        QCOMPARE(layout.pinned.at(layout.pinned.indexOf(u"prompts"_s) + 1), u"family"_s); // after its default predecessor
        QVERIFY(layout.utilities.contains(u"tags"_s));
        QVERIFY(layout.hidden.contains(u"tags"_s));
        QVERIFY(!layout.hidden.contains(u"library"_s));
        QCOMPARE(layout.pinned.size() + layout.utilities.size(), 17);
    }
};

QTEST_GUILESS_MAIN(TestSidebar)
#include "test_sidebar.moc"
