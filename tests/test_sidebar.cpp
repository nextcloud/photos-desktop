// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// d8-quality: the editable sidebar (SPEC §6.2, Apple §19.1).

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
        QCOMPARE(layout.pinned,
                 (QStringList{u"library"_s, u"recent"_s, u"favorites"_s, u"memories"_s, u"people"_s, u"places"_s}));
        QVERIFY(layout.utilities.contains(u"folders"_s));
        // The library's tools lead "More"; the pages to create and explore follow.
        QCOMPARE(layout.utilities.mid(0, 6),
                 (QStringList{u"folders"_s, u"tags"_s, u"archive"_s, u"trash"_s, u"cleanup"_s, u"backup"_s}));
        QCOMPARE(layout.utilities.mid(6),
                 (QStringList{u"insights"_s, u"travel"_s, u"thenNow"_s, u"prompts"_s, u"stickers"_s, u"family"_s}));
        QVERIFY(layout.isDefault());
        QCOMPARE(SidebarLayout::fromJson({}), layout);
        QCOMPARE(SidebarLayout::fromJson(layout.toJson()), layout);
    }

    void pinUnpinAndLibraryStays()
    {
        auto layout = SidebarLayout::defaults();
        QVERIFY(layout.unpin(u"places"_s));
        QCOMPARE(layout.utilities.first(), u"places"_s);
        QVERIFY(!layout.pinned.contains(u"places"_s));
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
        QVERIFY(layout.move(u"favorites"_s, -1));
        QCOMPARE(layout.pinned.mid(0, 3), (QStringList{u"library"_s, u"favorites"_s, u"recent"_s}));
        QVERIFY(!layout.move(u"favorites"_s, -1)); // never above Library
        QVERIFY(!layout.move(u"library"_s, 1));
        QVERIFY(!layout.move(u"family"_s, 1)); // last of More
        QVERIFY(layout.move(u"folders"_s, 1));
        QCOMPARE(layout.utilities.mid(0, 2), (QStringList{u"tags"_s, u"folders"_s}));
        QVERIFY(layout.moveBefore(u"people"_s, u"favorites"_s));
        QCOMPARE(layout.pinned.indexOf(u"people"_s) + 1, layout.pinned.indexOf(u"favorites"_s));
        QVERIFY(!layout.moveBefore(u"people"_s, u"library"_s));
        QVERIFY(!layout.moveBefore(u"people"_s, u"folders"_s)); // another group
    }

    void dragAndDropWithinTheGroup()
    {
        // memory-perf: the sidebar shows some rows of a group (hidden ones and those the server lacks are not there).
        auto layout = SidebarLayout::defaults();
        QVERIFY(layout.setHidden(u"people"_s, true));
        QVERIFY(layout.setHidden(u"recent"_s, true));
        QVERIFY(layout.pin(u"travel"_s));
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
        QCOMPARE(layout.pinned.mid(0, 3), (QStringList{u"library"_s, u"recent"_s, u"travel"_s})); // before Favorites
        QCOMPARE(layout.pinned.indexOf(u"travel"_s) + 1, layout.pinned.indexOf(u"favorites"_s));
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
        // Rows the stored layout lacks go after their default predecessor: Recently Added after Library, Family
        // Library after Stickers in More (Stickers is missing too: it goes after its own default predecessors).
        QCOMPARE(layout.pinned.at(1), u"recent"_s);
        QVERIFY(layout.pinned.contains(u"prompts"_s)); // kept where the user had it
        QCOMPARE(layout.utilities.at(layout.utilities.indexOf(u"stickers"_s) + 1), u"family"_s);
        QVERIFY(layout.utilities.contains(u"tags"_s));
        QVERIFY(layout.hidden.contains(u"tags"_s));
        QVERIFY(!layout.hidden.contains(u"library"_s));
        QCOMPARE(layout.pinned.size() + layout.utilities.size(), 18);
    }

    void aStoredOrderOutlivesANewDefaultOrder()
    {
        // A layout customised while "More" still began with Travel: its rows stay exactly where the user had them.
        const QStringList pinned{u"library"_s, u"favorites"_s, u"recent"_s, u"memories"_s, u"people"_s, u"places"_s};
        const QStringList utilities{u"travel"_s, u"thenNow"_s, u"prompts"_s, u"stickers"_s, u"family"_s, u"folders"_s,
                                    u"tags"_s,   u"archive"_s, u"cleanup"_s, u"insights"_s, u"trash"_s,  u"backup"_s};
        const QJsonObject json = QJsonObject::fromVariantMap(
            {{u"pinned"_s, pinned}, {u"utilities"_s, utilities}, {u"hidden"_s, QStringList{u"stickers"_s}}});
        const auto layout = SidebarLayout::fromJson(json);
        QCOMPARE(layout.pinned, pinned);
        QCOMPARE(layout.utilities, utilities);
        QVERIFY(layout.isHidden(u"stickers"_s));
        QVERIFY(!layout.isDefault());
    }
};

QTEST_GUILESS_MAIN(TestSidebar)
#include "test_sidebar.moc"
