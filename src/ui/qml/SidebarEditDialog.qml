// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos

/// d8-quality: Edit Sidebar… (Apple §19.1): every row with a check box to show it, Pin/Unpin between the first group and
/// Utilities, Move Up/Down within its group (the keyboard's way of dragging), and Restore Defaults. Library cannot be
/// hidden or moved; All Albums, Shared and the smart albums can be hidden but stay in the Albums group.
Dialog {
    id: dialog

    property var layout
    property var specs: ({})
    property var availableRow: id => true

    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    title: qsTr("Edit Sidebar")
    standardButtons: Dialog.Close
    width: Math.min(460, parent ? parent.width - 48 : 460)
    height: Math.min(620, parent ? parent.height - 48 : 620)

    onOpened: list.forceActiveFocus()

    readonly property var rows: {
        if (!layout || layout.revision < 0)
            return []
        const result = []
        const add = (group, ids) => ids.forEach(id => { if (dialog.availableRow(id)) result.push({ id: id, group: group }) })
        add(qsTr("Sidebar"), layout.allPinned)
        add(qsTr("Albums"), layout.albumGroupRows)
        add(qsTr("More"), layout.allUtilities)
        return result
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 8
        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: Theme.secondaryText
            text: qsTr("Choose the rows the sidebar shows and their order. Rows in More are shown when More is open.")
        }
        ListView {
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: dialog.rows
            keyNavigationEnabled: true
            activeFocusOnTab: true
            Accessible.role: Accessible.List
            Accessible.name: dialog.title
            section.property: "group"
            section.criteria: ViewSection.FullString
            section.delegate: Label {
                textFormat: Text.PlainText
                required property string section
                text: section
                font: Theme.captionFont
                color: Theme.secondaryText
                topPadding: 10
                bottomPadding: 4
                Accessible.role: Accessible.Heading
            }
            ScrollBar.vertical: ScrollBar {}
            delegate: ItemDelegate {
                id: rowDelegate
                required property var modelData
                required property int index
                readonly property string rowId: modelData.id
                readonly property bool inAlbums: dialog.layout.albumGroupRows.indexOf(rowId) >= 0
                readonly property bool shown: dialog.layout.revision >= 0 && !dialog.layout.isHidden(rowId)
                width: ListView.view.width
                highlighted: ListView.isCurrentItem
                text: (dialog.specs[rowId] || {}).text || rowId
                Accessible.name: text + ", " + (shown ? qsTr("shown") : qsTr("hidden"))
                Accessible.role: Accessible.ListItem
                // Space toggles the row; Ctrl+Up/Down move it (the keys of KDE's and GNOME's reorderable lists).
                Keys.onSpacePressed: show.toggle()
                Keys.onPressed: event => {
                    if ((event.modifiers & Qt.ControlModifier) && (event.key === Qt.Key_Up || event.key === Qt.Key_Down)) {
                        dialog.layout.move(rowId, event.key === Qt.Key_Up ? -1 : 1)
                        event.accepted = true
                    }
                }
                onClicked: ListView.view.currentIndex = index
                contentItem: RowLayout {
                    spacing: 6
                    CheckBox {
                        id: show
                        checked: rowDelegate.shown
                        enabled: dialog.layout.canHide(rowDelegate.rowId)
                        focusPolicy: Qt.NoFocus
                        Accessible.name: qsTr("Show %1").arg(rowDelegate.text)
                        onToggled: dialog.layout.setHidden(rowDelegate.rowId, !checked)
                        function toggle() { if (enabled) dialog.layout.setHidden(rowDelegate.rowId, rowDelegate.shown) }
                    }
                    Icon {
                        iconId: (dialog.specs[rowDelegate.rowId] || {}).icon || ""
                        color: Theme.secondaryText
                        size: 16
                    }
                    Label {
                        textFormat: Text.PlainText
                        Layout.fillWidth: true
                        text: rowDelegate.text
                        elide: Text.ElideRight
                        color: rowDelegate.shown ? Theme.text : Theme.secondaryText
                    }
                    ToolButton {
                        visible: !rowDelegate.inAlbums
                        enabled: dialog.layout.revision >= 0 && dialog.layout.canMove(rowDelegate.rowId, -1)
                        icon.name: Theme.iconName("back")
                        icon.source: Theme.iconSource("back")
                        rotation: 90
                        focusPolicy: Qt.NoFocus
                        Accessible.name: qsTr("Move %1 up").arg(rowDelegate.text)
                        ToolTip.visible: hovered || visualFocus
                        ToolTip.text: qsTr("Move Up")
                        onClicked: dialog.layout.move(rowDelegate.rowId, -1)
                    }
                    ToolButton {
                        visible: !rowDelegate.inAlbums
                        enabled: dialog.layout.revision >= 0 && dialog.layout.canMove(rowDelegate.rowId, 1)
                        icon.name: Theme.iconName("back")
                        icon.source: Theme.iconSource("back")
                        rotation: -90
                        focusPolicy: Qt.NoFocus
                        Accessible.name: qsTr("Move %1 down").arg(rowDelegate.text)
                        ToolTip.visible: hovered || visualFocus
                        ToolTip.text: qsTr("Move Down")
                        onClicked: dialog.layout.move(rowDelegate.rowId, 1)
                    }
                    Button {
                        visible: !rowDelegate.inAlbums
                        enabled: dialog.layout.isPinned(rowDelegate.rowId) ? dialog.layout.canUnpin(rowDelegate.rowId) : true
                        focusPolicy: Qt.NoFocus
                        text: dialog.layout.revision >= 0 && dialog.layout.isPinned(rowDelegate.rowId) ? qsTr("Unpin") : qsTr("Pin")
                        Accessible.name: (dialog.layout.isPinned(rowDelegate.rowId) ? qsTr("Move %1 to More") : qsTr("Pin %1 to the sidebar")).arg(rowDelegate.text)
                        onClicked: dialog.layout.isPinned(rowDelegate.rowId) ? dialog.layout.unpin(rowDelegate.rowId) : dialog.layout.pin(rowDelegate.rowId)
                    }
                }
            }
        }
        Button {
            text: qsTr("Restore Defaults")
            enabled: dialog.layout && !dialog.layout.isDefault
            onClicked: dialog.layout.restoreDefaults()
        }
    }
}
