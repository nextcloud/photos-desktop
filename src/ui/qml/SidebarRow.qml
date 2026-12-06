// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

/// One row of the sidebar, drawn the way each platform draws its navigation list.
AbstractButton {
    id: row

    property string iconId
    property string count
    property bool selected: false
    property bool indent: false

    implicitHeight: Theme.sidebarRowHeight
    Layout.fillWidth: true
    focusPolicy: Qt.TabFocus
    hoverEnabled: true

    // d8-quality: accessibility and keyboard. A navigation item that says when it is the current page; Up/Down move
    // between the rows, the Menu key or Shift+F10 open the row's context menu (as a right click does).
    signal contextMenuRequested()
    readonly property bool isSidebarRow: true
    Accessible.role: Accessible.ListItem
    Accessible.name: count.length > 0 ? qsTr("%1, %2").arg(text).arg(count) : text
    Accessible.selected: selected
    Accessible.selectable: true
    Accessible.onPressAction: clicked()
    Keys.onUpPressed: event => step(false, event)
    Keys.onDownPressed: event => step(true, event)
    Keys.onPressed: event => {
        if (event.key === Qt.Key_Menu || (event.key === Qt.Key_F10 && (event.modifiers & Qt.ShiftModifier))) {
            row.contextMenuRequested()
            event.accepted = true
        }
    }
    function step(forward, event) {
        let next = row.nextItemInFocusChain(forward)
        while (next && next !== row && !next.isSidebarRow && next.collapsible === undefined)
            next = next.nextItemInFocusChain(forward)
        if (next && next !== row && (next.isSidebarRow || next.collapsible)) {
            next.forceActiveFocus(Qt.TabFocusReason)
            event.accepted = true
        }
    }
    TapHandler {
        acceptedButtons: Qt.RightButton
        onTapped: row.contextMenuRequested()
    }

    readonly property bool macSelected: Theme.isMac && selected
    readonly property color foreground: macSelected ? "white" : Theme.text

    background: Item {
        Rectangle {
            anchors.fill: parent
            anchors.leftMargin: Theme.isWindows ? 4 : 6
            anchors.rightMargin: Theme.isWindows ? 4 : 6
            radius: Theme.radius + (Theme.isGnome ? 2 : 0)
            color: {
                if (row.selected) {
                    if (Theme.isMac)
                        return Theme.accentFill // d8-quality: white text on it 5:1
                    if (Theme.isKde)
                        return Qt.rgba(Theme.accent.r, Theme.accent.g, Theme.accent.b, 0.22)
                    return Theme.selectionFill
                }
                if (row.hovered || row.visualFocus)
                    return Qt.rgba(Theme.text.r, Theme.text.g, Theme.text.b, Theme.isWindows ? 0.04 : 0.06)
                return "transparent"
            }
            border.width: Theme.isKde && row.selected ? 1 : 0
            border.color: Theme.accent
            Behavior on color { ColorAnimation { duration: Motion.fade > 0 ? Math.min(Motion.fade, 150) : 0 } } // d8-quality
        }
        // Windows 11 NavigationView: the accent pill at the left of the selected row; it grows in (d8-quality, Fluent's
        // selection indicator), appears at once with Reduce Motion.
        Rectangle {
            visible: Theme.isWindows && height > 0
            width: 3
            height: row.selected ? 16 : 0
            Behavior on height { NumberAnimation { duration: Motion.normal; easing.type: Motion.enterEasing } }
            radius: 1.5
            x: 4
            anchors.verticalCenter: parent.verticalCenter
            color: Theme.accent
        }
    }

    contentItem: RowLayout {
        spacing: Theme.isWindows ? 14 : 10
        Item { implicitWidth: (Theme.isWindows ? 12 : 10) + (row.indent ? 14 : 0) }
        Icon {
            iconId: row.iconId
            size: Theme.isMac ? 16 : 17
            color: row.macSelected ? Theme.textOnAccent : (Theme.isMac || Theme.isKde ? Theme.accent : Theme.text)
            visible: row.iconId.length > 0
        }
        Label {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            text: row.text
            elide: Text.ElideRight
            color: row.foreground
            font.weight: Theme.isGnome && row.selected ? Font.DemiBold : Font.Normal
        }
        Label {
            textFormat: Text.PlainText
            text: row.count
            visible: row.count.length > 0
            color: row.macSelected ? Theme.textOnAccent : Theme.secondaryText // d8-quality: 5:1 on the selection (0.8 was 3.8:1)
            font: Theme.smallFont
        }
        Item { implicitWidth: 8 }
    }
}
