// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "SidebarLayout.h"

#include <QJsonArray>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace ncp::domain {

namespace {
// The first group holds what people open every day; the rest waits under "More" (collapsed) until it is pinned. A
// layout stored by an older version keeps its rows where they were; only rows it does not know take these places.
const QStringList defaultPinned = {u"library"_s, u"recent"_s, u"favorites"_s, u"memories"_s, u"people"_s, u"places"_s};
// "More" starts with the library's everyday tools; the pages to create and explore follow.
const QStringList defaultUtilities = {u"folders"_s, u"tags"_s,    u"archive"_s,  u"trash"_s,
                                      u"cleanup"_s, u"backup"_s,  u"insights"_s, u"travel"_s,
                                      u"thenNow"_s, u"prompts"_s, u"stickers"_s, u"family"_s};

QStringList strings(const QJsonValue &value)
{
    QStringList result;
    const auto array = value.toArray();
    for (const auto &item : array)
        if (item.isString() && !result.contains(item.toString()))
            result.append(item.toString());
    return result;
}
} // namespace

SidebarLayout SidebarLayout::defaults()
{
    return {defaultPinned, defaultUtilities, {}, {}};
}

QStringList SidebarLayout::albumGroupRows()
{
    return {u"smartAlbums"_s, u"albums"_s, u"shared"_s};
}

QStringList SidebarLayout::allRows()
{
    return defaultPinned + defaultUtilities + albumGroupRows();
}

bool SidebarLayout::isDefault() const
{
    return *this == defaults();
}

bool SidebarLayout::pin(const QString &row)
{
    if (!utilities.contains(row))
        return false;
    utilities.removeAll(row);
    pinned.append(row);
    return true;
}

bool SidebarLayout::unpin(const QString &row)
{
    if (!canUnpin(row) || !pinned.contains(row))
        return false;
    pinned.removeAll(row);
    utilities.prepend(row);
    return true;
}

bool SidebarLayout::move(const QString &row, int delta)
{
    QStringList *group = pinned.contains(row) ? &pinned : utilities.contains(row) ? &utilities : nullptr;
    if (!group || delta == 0)
        return false;
    const int from = int(group->indexOf(row));
    const int to = from + delta;
    if (to < 0 || to >= group->size())
        return false;
    // Library stays the first row of the first group.
    if (group == &pinned && (row == u"library"_s || (to == 0 && pinned.first() == u"library"_s)))
        return false;
    group->move(from, to);
    return true;
}

bool SidebarLayout::moveBefore(const QString &row, const QString &before)
{
    QStringList *group = pinned.contains(row) ? &pinned : utilities.contains(row) ? &utilities : nullptr;
    if (!group || row == before || (!before.isEmpty() && !group->contains(before)))
        return false;
    if (group == &pinned && (row == u"library"_s || before == u"library"_s))
        return false;
    group->removeAll(row);
    if (before.isEmpty())
        group->append(row);
    else
        group->insert(group->indexOf(before), row);
    return true;
}

std::optional<QString> SidebarLayout::dropBefore(const QString &row, const QStringList &visibleRows, int slot) const
{
    const QStringList *group = pinned.contains(row) ? &pinned : utilities.contains(row) ? &utilities : nullptr;
    const auto from = visibleRows.indexOf(row);
    if (!group || from < 0 || slot < 0 || slot > visibleRows.size())
        return std::nullopt;
    for (const QString &other : visibleRows) {
        if (!group->contains(other))
            return std::nullopt; // the rows of another group
    }
    // Dropped where it is: in the gap above or below itself.
    if (slot == from || slot == from + 1)
        return std::nullopt;
    const QString before = slot < visibleRows.size() ? visibleRows.at(slot) : QString();
    auto copy = *this;
    if (!copy.moveBefore(row, before))
        return std::nullopt;
    return before;
}

bool SidebarLayout::drop(const QString &row, const QStringList &visibleRows, int slot)
{
    const auto before = dropBefore(row, visibleRows, slot);
    return before && moveBefore(row, *before);
}

int SidebarLayout::slotAt(const QList<double> &rowCentres, double y)
{
    int slot = 0;
    for (const double centre : rowCentres) {
        if (y > centre)
            ++slot;
    }
    return slot;
}

bool SidebarLayout::setHidden(const QString &row, bool hide)
{
    if (!allRows().contains(row) || (hide && !canHide(row)) || hidden.contains(row) == hide)
        return false;
    if (hide)
        hidden.insert(row);
    else
        hidden.remove(row);
    return true;
}

void SidebarLayout::pinAlbum(const QString &albumId)
{
    if (!albumId.isEmpty() && !pinnedAlbums.contains(albumId))
        pinnedAlbums.append(albumId);
}

void SidebarLayout::unpinAlbum(const QString &albumId)
{
    pinnedAlbums.removeAll(albumId);
}

QJsonObject SidebarLayout::toJson() const
{
    QStringList hiddenList(hidden.begin(), hidden.end());
    hiddenList.sort();
    return {{u"pinned"_s, QJsonArray::fromStringList(pinned)},
            {u"utilities"_s, QJsonArray::fromStringList(utilities)},
            {u"hidden"_s, QJsonArray::fromStringList(hiddenList)},
            {u"pinnedAlbums"_s, QJsonArray::fromStringList(pinnedAlbums)}};
}

SidebarLayout SidebarLayout::fromJson(const QJsonObject &json)
{
    if (json.isEmpty())
        return defaults();
    SidebarLayout layout;
    const QStringList known = defaultPinned + defaultUtilities;
    for (const QString &row : strings(json.value(u"pinned"_s)))
        if (known.contains(row))
            layout.pinned.append(row);
    for (const QString &row : strings(json.value(u"utilities"_s)))
        if (known.contains(row) && !layout.pinned.contains(row))
            layout.utilities.append(row);
    // Library always leads the first group.
    layout.utilities.removeAll(u"library"_s);
    layout.pinned.removeAll(u"library"_s);
    layout.pinned.prepend(u"library"_s);
    // Rows the stored layout does not know go where the default has them (after their default predecessor).
    const auto place = [&](const QStringList &defaults, QStringList &group) {
        for (int i = 0; i < defaults.size(); ++i) {
            const QString &row = defaults.at(i);
            if (layout.pinned.contains(row) || layout.utilities.contains(row))
                continue;
            int at = 0;
            for (int j = i - 1; j >= 0; --j) {
                if (const int index = int(group.indexOf(defaults.at(j))); index >= 0) {
                    at = index + 1;
                    break;
                }
            }
            if (&group == &layout.pinned)
                at = std::max(at, 1); // after Library
            group.insert(at, row);
        }
    };
    place(defaultPinned, layout.pinned);
    place(defaultUtilities, layout.utilities);
    for (const QString &row : strings(json.value(u"hidden"_s)))
        if (allRows().contains(row) && canHide(row))
            layout.hidden.insert(row);
    layout.pinnedAlbums = strings(json.value(u"pinnedAlbums"_s));
    return layout;
}

} // namespace ncp::domain
