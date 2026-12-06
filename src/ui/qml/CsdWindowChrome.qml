// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Effects
import Nextcloud.Photos

/// linux-polish: what the window manager's frame does for a frameless GNOME window (client-side decorations): resize
/// from the edges and corners, the thin outline, and libadwaita's rounded corners (12 px) where a compositor makes the
/// corners transparent. Put one into a window whose `flags` include Qt.FramelessWindowHint on GNOME (see Csd.enabled)
/// and whose `color` is transparent while `radius` > 0 (a PageHeader used as the window's `header` gets
/// `cornerRadius: chrome.radius`); it does nothing elsewhere, or while the window is maximised or
/// full screen.
Item {
    id: chrome

    readonly property var targetWindow: Window.window
    readonly property bool active: Csd.enabled && !!targetWindow && (targetWindow.flags & Qt.FramelessWindowHint) !== 0
    readonly property bool windowed: active && targetWindow.visibility === Window.Windowed
    /// The corner radius the window is drawn with now (0 when maximised).
    readonly property real radius: windowed && Csd.roundedCorners ? 12 : 0
    /// Painted under the content while the corners are rounded (the window itself is transparent then).
    property color backgroundColor: Theme.contentBackground
    readonly property int border: 6
    readonly property int corner: 14
    /// The item that holds the window's background and content: it is drawn through the corner mask, and the frame
    /// lies over it. (An ApplicationWindow's header lies outside it: a PageHeader used as `header` rounds its own top
    /// corners with `cornerRadius`. The window's root item itself cannot be drawn through a layer.)
    readonly property Item windowItem: active && targetWindow.contentItem
                                       ? (targetWindow.contentItem.parent || targetWindow.contentItem) : null
    /// The window's root item (holds the header too): the outline and the resize edges lie over all of it.
    readonly property Item rootItem: {
        if (!windowItem)
            return null
        let item = windowItem
        while (item.parent)
            item = item.parent
        return item
    }

    anchors.fill: parent

    Rectangle {
        parent: chrome.windowItem ? chrome.windowItem : chrome
        anchors.fill: parent
        z: -1000
        visible: chrome.radius > 0
        color: chrome.backgroundColor
    }

    // The rounded corners.
    Item {
        id: cornerMask
        // Below a window header the masked item starts lower: only its bottom corners are the window's.
        readonly property bool belowHeader: !!chrome.windowItem && chrome.windowItem.y > 0
        width: chrome.windowItem ? chrome.windowItem.width : chrome.width
        height: chrome.windowItem ? chrome.windowItem.height : chrome.height
        visible: false
        layer.enabled: chrome.radius > 0
        Rectangle {
            anchors.fill: parent
            topLeftRadius: cornerMask.belowHeader ? 0 : chrome.radius
            topRightRadius: cornerMask.belowHeader ? 0 : chrome.radius
            bottomLeftRadius: chrome.radius
            bottomRightRadius: chrome.radius
            color: "black"
        }
    }
    Binding {
        when: !!chrome.windowItem
        target: chrome.windowItem ? chrome.windowItem.layer : null
        property: "enabled"
        value: chrome.radius > 0
    }
    Binding {
        when: !!chrome.windowItem
        target: chrome.windowItem ? chrome.windowItem.layer : null
        property: "effect"
        value: maskEffect
    }
    Component {
        id: maskEffect
        MultiEffect {
            maskEnabled: true
            maskSource: cornerMask
            maskThresholdMin: 0.5
            maskSpreadAtMin: 1.0
        }
    }

    Item {
        id: frame
        parent: chrome.rootItem ? chrome.rootItem : chrome
        anchors.fill: parent
        z: 100000
        visible: chrome.windowed

        // The outline libadwaita draws around a window that is not maximised.
        Rectangle {
            anchors.fill: parent
            radius: chrome.radius
            color: "transparent"
            border.width: 1
            border.color: Theme.dark ? Qt.rgba(1, 1, 1, 0.09) : Qt.rgba(0, 0, 0, 0.14)
        }

        // Resizing from the edges and corners.
        component Edge: MouseArea {
            required property int edges
            acceptedButtons: Qt.LeftButton
            hoverEnabled: true
            onPressed: chrome.targetWindow.startSystemResize(edges)
        }
        Edge { edges: Qt.TopEdge; cursorShape: Qt.SizeVerCursor
               x: chrome.corner; width: frame.width - 2 * chrome.corner; height: chrome.border / 2 }
        Edge { edges: Qt.BottomEdge; cursorShape: Qt.SizeVerCursor
               x: chrome.corner; y: frame.height - chrome.border; width: frame.width - 2 * chrome.corner; height: chrome.border }
        Edge { edges: Qt.LeftEdge; cursorShape: Qt.SizeHorCursor
               y: chrome.corner; width: chrome.border; height: frame.height - 2 * chrome.corner }
        Edge { edges: Qt.RightEdge; cursorShape: Qt.SizeHorCursor
               x: frame.width - chrome.border; y: chrome.corner; width: chrome.border; height: frame.height - 2 * chrome.corner }
        Edge { edges: Qt.TopEdge | Qt.LeftEdge; cursorShape: Qt.SizeFDiagCursor; width: chrome.corner / 2; height: chrome.corner / 2 }
        Edge { edges: Qt.TopEdge | Qt.RightEdge; cursorShape: Qt.SizeBDiagCursor
               x: frame.width - chrome.corner / 2; width: chrome.corner / 2; height: chrome.corner / 2 }
        Edge { edges: Qt.BottomEdge | Qt.LeftEdge; cursorShape: Qt.SizeBDiagCursor
               y: frame.height - chrome.corner; width: chrome.corner; height: chrome.corner }
        Edge { edges: Qt.BottomEdge | Qt.RightEdge; cursorShape: Qt.SizeFDiagCursor
               x: frame.width - chrome.corner; y: frame.height - chrome.corner; width: chrome.corner; height: chrome.corner }
    }
}
