// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// The Presets tool (SPEC §7.15, EDIT-FORMAT §5; Apple PresetsPanel): built-in looks and the user's own, each shown on
/// this photo. Clicking one applies its look (the crop and turns stay). The user's presets are kept in their
/// Nextcloud and shared with the Apple app.
ColumnLayout {
    id: panel

    required property var model
    property bool active: false
    readonly property var presets: App.session && App.session.edits ? App.session.edits.presets : null

    onActiveChanged: if (active) { panel.model.renderPresetThumbnails(); if (presets) presets.sync() }
    spacing: Theme.spacingS

    Connections {
        target: panel.presets
        function onPresetsChanged() { if (panel.active) panel.model.renderPresetThumbnails() }
    }

    GridView {
        id: grid
        Layout.fillWidth: true
        Layout.fillHeight: true
        clip: true
        leftMargin: Theme.margin - 4
        rightMargin: Theme.margin - 4
        topMargin: Theme.spacingS
        cellWidth: Math.floor((width - leftMargin - rightMargin) / 3)
        cellHeight: cellWidth + 34
        model: panel.presets ? panel.presets.presets : []
        delegate: Item {
            id: cell
            required property var modelData
            width: grid.cellWidth
            height: grid.cellHeight
            Rectangle {
                id: frame
                anchors.horizontalCenter: parent.horizontalCenter
                y: 2
                width: parent.width - 10
                height: width
                radius: Theme.radius + 2
                color: Theme.placeholder
                EditorCanvas {
                    anchors.fill: parent
                    anchors.margins: 2
                    model: panel.model
                    variant: "preset:" + cell.modelData.id
                    fill: true
                    clip: true
                }
            }
            Label {
                textFormat: Text.PlainText
                anchors.top: frame.bottom
                anchors.topMargin: 2
                anchors.horizontalCenter: parent.horizontalCenter
                width: parent.width - 4
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                maximumLineCount: 2
                elide: Text.ElideRight
                font: Theme.smallFont
                text: cell.modelData.name
            }
            TapHandler { onTapped: panel.model.applyPreset(cell.modelData.id) }
            TapHandler {
                acceptedButtons: Qt.RightButton
                enabled: !cell.modelData.builtIn
                onTapped: presetMenu.popup()
            }
            Menu {
                id: presetMenu
                MenuItem {
                    text: qsTr("Rename…")
                    onTriggered: { nameDialog.renaming = cell.modelData.id; nameDialog.text = cell.modelData.name; nameDialog.open() }
                }
                MenuItem {
                    text: qsTr("Delete Preset")
                    onTriggered: panel.presets.remove(cell.modelData.id)
                }
            }
            Accessible.role: Accessible.Button
            Accessible.name: cell.modelData.name
        }
    }
    Button {
        Layout.leftMargin: Theme.margin
        Layout.bottomMargin: Theme.spacingM
        text: qsTr("Save Look as Preset…")
        enabled: !panel.model.isOriginal
        onClicked: { nameDialog.renaming = ""; nameDialog.text = ""; nameDialog.open() }
    }
    Label {
        Layout.leftMargin: Theme.margin
        Layout.rightMargin: Theme.margin
        Layout.bottomMargin: Theme.spacingM
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        font: Theme.smallFont
        color: Theme.secondaryText
        text: qsTr("Right-click one of your presets to rename or delete it.")
    }

    Dialog {
        id: nameDialog
        property string renaming: ""
        property alias text: nameField.text
        parent: Overlay.overlay // not in the layout
        anchors.centerIn: parent // qmllint disable Quick.layout-positioning
        modal: true
        title: renaming.length > 0 ? qsTr("Rename Preset") : qsTr("Save Look as Preset")
        standardButtons: Dialog.Cancel | Dialog.Save
        onOpened: nameField.forceActiveFocus()
        TextField {
            id: nameField
            implicitWidth: 300
            placeholderText: qsTr("Name")
            Accessible.name: placeholderText
            onAccepted: nameDialog.accept()
        }
        onAccepted: {
            if (renaming.length > 0)
                panel.presets.rename(renaming, nameField.text)
            else
                panel.model.saveLookAsPreset(nameField.text)
        }
    }
}
