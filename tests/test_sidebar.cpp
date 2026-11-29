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

    void dragAndDropWithinTheGroup()
    {
        // memory-perf: the sidebar shows some rows of a group (hidden ones and those the server lacks are not there).
        auto layout = SidebarLayout::defaults();
        QVERIFY(layout.setHidden(u"people"_s, true));
        const QStringList shown{u"library"_s, u"favorites"_s, u"memories"_s, u"places"_s, u"travel"_s};
        // Memories dragged into the gap above Favorites.
        QCOMPARE(layout.dropBefore(u"memories"_s, shown, 1), std::optional<QString>(u"favorites"_s));
        // Dropped where it was (the gap above or below itself): nothing.
        QCOMPARE(layout.dropBefore(u"memories"_s, shown, 2), std::nullopt);
        QCOMPARE(layout.dropBefore(u"memories"_s, shown, 3), std::nullopt);
        // Never above Library; Library itself does not move.
        QCOMPARE(layout.dropBefore(u"memories"_s, shown, 0), std::nullopt);
        QCOMPARE(layout.dropBefore(u"library"_s, shown, 3), std::nullopt);
        // Below the last shown row: after it, also after the hidden rows of the group.
        QCOMPARE(layout.dropBefore(u"favorites"_s, shown, 5), std::optional<QString>(QString()));
        // Out of range, a row of another group, rows of another group.
        QCOMPARE(layout.dropBefore(u"favorites"_s, shown, 6), std::nullopt);
        QCOMPARE(layout.dropBefore(u"tags"_s, shown, 1), std::nullopt);
        QCOMPARE(layout.dropBefore(u"favorites"_s, {u"favorites"_s, u"tags"_s}, 2), std::nullopt);

        QVERIFY(layout.drop(u"travel"_s, shown, 1));
        QCOMPARE(layout.pinned.mid(0, 4), (QStringList{u"library"_s, u"travel"_s, u"favorites"_s, u"memories"_s}));
        QVERIFY(layout.isHidden(u"people"_s)); // hidden rows keep their place and state
        QVERIFY(!layout.drop(u"travel"_s, {u"library"_s, u"travel"_s, u"favorites"_s}, 1));

        // Utilities: the last row to the top.
        const QStringList utilities = layout.utilities;
        QVERIFY(layout.drop(u"backup"_s, utilities, 0));
        QCOMPARE(layout.utilities.first(), u"backup"_s);

        // The gap under the pointer: rows centred at 10, 30, 50.
        QCOMPARE(SidebarLayout::slotAt({10, 30, 50}, 0), 0);
        QCOMPARE(SidebarLayout::slotAt({10, 30, 50}, 25), 1);
        QCOMPARE(SidebarLayout::slotAt({10, 30, 50}, 49), 2);
        QCOMPARE(SidebarLayout::slotAt({10, 30, 50}, 80), 3);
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
