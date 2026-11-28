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
                        return Theme.accent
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
            Behavior on color { ColorAnimation { duration: 90 } }
        }
        // Windows 11 NavigationView: the accent pill at the left of the selected row.
        Rectangle {
            visible: Theme.isWindows && row.selected
            width: 3
            height: 16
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
            color: row.macSelected ? "white" : (Theme.isMac || Theme.isKde ? Theme.accent : Theme.text)
            visible: row.iconId.length > 0
        }
        Label {
            Layout.fillWidth: true
            text: row.text
            elide: Text.ElideRight
            color: row.foreground
            font.weight: Theme.isGnome && row.selected ? Font.DemiBold : Font.Normal
        }
        Label {
            text: row.count
            visible: row.count.length > 0
            color: row.macSelected ? Qt.rgba(1, 1, 1, 0.8) : Theme.secondaryText
            font: Theme.smallFont
        }
        Item { implicitWidth: 8 }
    }
}
