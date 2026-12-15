// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import Nextcloud.Photos

/// memory-perf: drags a row of the editable sidebar up or down within its group (Apple §19.1), as Finder's and the
/// Photos app's sidebars do: the row dims, a line shows the gap it goes into, letting go puts it there. Library stays
/// first; rows never change group by dragging (Pin to Sidebar / Move to Utilities do that). Move Up/Down in the row's
/// context menu stay for the keyboard.
Item {
    id: drag

    /// The row this belongs to (its `rowId` and the column all rows are in).
    required property Item row
    required property Item column
    required property SidebarLayoutModel layout
    readonly property string rowId: row.rowId
    readonly property bool active: handler.active
    /// The gap the row would go into (-1: none, or a drop that changes nothing).
    property int slot: -1

    anchors.fill: parent

    /// The rows of this row's group as the sidebar shows them, top to bottom.
    function groupRows() {
        const group = layout.isPinned(rowId) ? layout.pinnedRows : layout.utilityRows
        const result = []
        for (let i = 0; i < column.children.length; ++i) {
            const child = column.children[i]
            if (child && child.visible && child.rowId !== undefined && group.indexOf(child.rowId) >= 0)
                result.push(child)
        }
        result.sort((a, b) => a.y - b.y)
        return result
    }
    /// The gap a drag at `y` (in the column's coordinates) points at, or -1 when dropping there changes nothing.
    function slotAt(y) {
        const rows = groupRows()
        const ids = rows.map(r => r.rowId)
        const s = layout.slotAt(rows.map(r => r.y + r.height / 2), y)
        return layout.canDrop(rowId, ids, s) ? s : -1
    }
    /// Puts the row into the gap at `y`; true when it moved.
    function dropAt(y) {
        const rows = groupRows()
        return layout.drop(rowId, rows.map(r => r.rowId), layout.slotAt(rows.map(r => r.y + r.height / 2), y))
    }
    /// Automation: a drag that moves the row by `places` places (negative: up), as the handler does it: the pointer
    /// goes from the row's centre a quarter row past the centre of the row `places` away.
    function simulate(places) {
        column.ensurePolished() // where the rows are now, also in a window that has not been drawn since
        const rows = groupRows()
        const from = rows.indexOf(row)
        if (from < 0)
            return false // the row is not shown (More is closed): nothing to drag
        const to = Math.max(0, Math.min(rows.length - 1, from + places))
        const y = rows[to].y + rows[to].height / 2 + Math.sign(places) * rows[to].height / 4
        slot = slotAt(y)
        const moved = dropAt(y)
        slot = -1
        return moved
    }

    DragHandler {
        id: handler
        target: null
        xAxis.enabled: false
        enabled: drag.rowId !== "library"
        cursorShape: active ? Qt.ClosedHandCursor : Qt.ArrowCursor
        grabPermissions: PointerHandler.CanTakeOverFromAnything
        readonly property real columnY: drag.column.mapFromItem(null, 0, centroid.scenePosition.y).y
        onColumnYChanged: if (active) drag.slot = drag.slotAt(columnY)
        onActiveChanged: {
            if (!active && drag.slot >= 0)
                drag.dropAt(columnY)
            drag.slot = -1
        }
    }

    // The gap the row goes into.
    Rectangle {
        readonly property var rows: drag.slot >= 0 ? drag.groupRows() : []
        readonly property real gapY: rows.length === 0 ? 0
                                     : drag.slot < rows.length ? rows[drag.slot].y - 1
                                                               : rows[rows.length - 1].y + rows[rows.length - 1].height + 1
        visible: drag.slot >= 0
        x: Theme.isWindows ? 8 : 12
        width: drag.width - 2 * x
        height: 2
        radius: 1
        y: drag.mapFromItem(drag.column, 0, gapY).y - height / 2
        color: Theme.accent
        z: 10
    }
}
