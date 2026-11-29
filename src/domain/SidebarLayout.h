// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The editable sidebar (SPEC §6.3, Apple §19.1): which rows are in the first group ("pinned") and which in Utilities,
// their order, which are hidden, and the albums pinned to the top of the Albums group. Library cannot be hidden or
// unpinned; All Albums and Shared stay in their group (they can be hidden). Rows the stored layout does not know (added
// by a later version) appear where the default puts them. Stored as JSON per account; the default stores nothing.
// Ported in spirit from photos-apple: PhotosAppUI/Shell/Sidebar.swift (SidebarLayout).

#pragma once

#include <QJsonObject>
#include <QSet>
#include <QStringList>

#include <optional>

namespace ncp::domain {

struct SidebarLayout
{
    QStringList pinned;
    QStringList utilities;
    QSet<QString> hidden;
    QStringList pinnedAlbums;

    /// The rows of the default sidebar, in order.
    static SidebarLayout defaults();
    /// Rows of the Albums group that can be hidden but not moved.
    static QStringList albumGroupRows();
    /// Every row id the sidebar knows (first group, Utilities, Albums group).
    static QStringList allRows();

    static bool canHide(const QString &row) { return row != QLatin1String("library"); }
    static bool canUnpin(const QString &row) { return row != QLatin1String("library"); }
    bool isPinned(const QString &row) const { return pinned.contains(row); }
    bool isHidden(const QString &row) const { return hidden.contains(row); }
    bool isDefault() const;

    /// Moves a Utilities row to the end of the first group. False when it cannot.
    bool pin(const QString &row);
    /// Moves a first-group row to the top of Utilities. False for Library and unknown rows.
    bool unpin(const QString &row);
    /// Moves a row within its group by `delta` places (−1 up, +1 down). False at the ends.
    bool move(const QString &row, int delta);
    /// Puts `row` before `before` in the same group (drag and drop); `before` empty: at the end.
    bool moveBefore(const QString &row, const QString &before);
    // memory-perf: drag to reorder (Apple §19.1). `visibleRows` are the rows of the group as the sidebar shows them,
    // `slot` the gap the row is dropped in (0: above the first, `visibleRows.size()`: below the last).
    /// The row to put the dragged row before ("" = at the end), or nothing when the drop changes nothing or is not
    /// allowed (another group, above Library).
    std::optional<QString> dropBefore(const QString &row, const QStringList &visibleRows, int slot) const;
    /// Applies `dropBefore`. False when nothing moved.
    bool drop(const QString &row, const QStringList &visibleRows, int slot);
    /// The gap a drag at `y` points at, given the centres of the group's rows from top to bottom.
    static int slotAt(const QList<double> &rowCentres, double y);
    bool setHidden(const QString &row, bool hide);
    void pinAlbum(const QString &albumId);
    void unpinAlbum(const QString &albumId);

    QJsonObject toJson() const;
    /// Reads a stored layout; unknown ids are dropped, missing rows come back at their default place.
    static SidebarLayout fromJson(const QJsonObject &json);

    bool operator==(const SidebarLayout &other) const = default;
};

} // namespace ncp::domain
