// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// Import from a camera, memory card or phone (SPEC §8.2): the device's photos and videos grouped by day, marked New,
/// Already on your Nextcloud or Imported before; destination and optional album; "Delete from the device after a
/// verified upload"; what to do the next time this device is connected.
ApplicationWindow {
    id: importWindow
    width: 980
    height: 720
    minimumWidth: 640
    minimumHeight: 480
    title: Backup.importDeviceLabel.length > 0 ? qsTr("Import from %1").arg(Backup.importDeviceLabel) : qsTr("Import from Device")
    color: Theme.contentBackground

    header: PageHeader {
        title: importWindow.title
        subtitle: Backup.importScanning ? qsTr("Reading the device…")
                  : qsTr("%1 new of %2").arg(Backup.importNewCount).arg(Backup.importTotalCount)
        HeaderButton {
            text: qsTr("Select New")
            iconId: "select"
            primary: true
            onClicked: Backup.selectImport("new")
        }
        HeaderButton {
            text: qsTr("Select All")
            iconId: "check"
            onClicked: Backup.selectImport("all")
        }
        HeaderButton {
            text: qsTr("Select None")
            iconId: "close"
            onClicked: Backup.selectImport("none")
        }
        HeaderButton {
            text: qsTr("Read Again")
            iconId: "refresh"
            onClicked: Backup.rescanImport()
        }
    }

    readonly property int selectedCount: {
        let n = 0
        const days = Backup.importDays
        for (let d = 0; d < days.length; ++d)
            for (let i = 0; i < days[d].items.length; ++i)
                if (days[d].items[i].selected)
                    ++n
        return n
    }

    BusyIndicator {
        anchors.centerIn: parent
        running: Backup.importScanning
        visible: running
    }

    Label {
        anchors.centerIn: parent
        visible: !Backup.importScanning && Backup.importTotalCount === 0
        text: qsTr("No photos or videos on this device.")
        color: Theme.secondaryText
    }

    ListView {
        id: days
        anchors.fill: parent
        anchors.margins: Theme.margin
        clip: true
        spacing: 16
        model: Backup.importDays
        ScrollBar.vertical: ScrollBar {}
        delegate: ColumnLayout {
            required property var modelData
            width: days.width
            spacing: 6
            Label {
                text: modelData.title
                font: Theme.sectionFont
            }
            Flow {
                Layout.fillWidth: true
                spacing: 4
                Repeater {
                    model: modelData.items
                    delegate: Item {
                        id: tile
                        required property var modelData
                        width: 132
                        height: 132
                        Rectangle { anchors.fill: parent; color: Theme.placeholder }
                        Image {
                            anchors.fill: parent
                            fillMode: Image.PreserveAspectCrop
                            asynchronous: true
                            sourceSize: Qt.size(264, 264)
                            source: tile.modelData.url
                            opacity: tile.modelData.mark === "new" ? 1 : 0.6
                        }
                        Rectangle {
                            anchors.fill: parent
                            color: "transparent"
                            border.color: Theme.accent
                            border.width: tile.modelData.selected ? 3 : 0
                        }
                        // Mark: New / Already on your Nextcloud / Imported before.
                        Rectangle {
                            visible: tile.modelData.mark !== "new"
                            anchors.left: parent.left
                            anchors.bottom: parent.bottom
                            anchors.margins: 4
                            height: 20
                            width: markLabel.implicitWidth + 12
                            radius: 10
                            color: Qt.rgba(0, 0, 0, 0.6)
                            Label {
                                id: markLabel
                                anchors.centerIn: parent
                                color: "white"
                                font: Theme.smallFont
                                text: tile.modelData.mark === "importedBefore" ? qsTr("Imported before") : qsTr("On your Nextcloud")
                            }
                        }
                        Rectangle {
                            visible: tile.modelData.mark === "new"
                            anchors.left: parent.left
                            anchors.top: parent.top
                            anchors.margins: 4
                            height: 18
                            width: newLabel.implicitWidth + 10
                            radius: 9
                            color: Theme.accent
                            Label { id: newLabel; anchors.centerIn: parent; color: "white"; font: Theme.smallFont; text: qsTr("New") }
                        }
                        CheckBox {
                            anchors.right: parent.right
                            anchors.top: parent.top
                            checked: tile.modelData.selected
                            onToggled: Backup.setImportSelected(tile.modelData.relativePath, checked)
                            Accessible.name: tile.modelData.name
                        }
                        Icon {
                            visible: tile.modelData.isVideo
                            anchors.right: parent.right
                            anchors.bottom: parent.bottom
                            anchors.margins: 6
                            iconId: "video"
                            size: 14
                            color: "white"
                        }
                        MouseArea {
                            anchors.fill: parent
                            z: -1
                            onClicked: Backup.setImportSelected(tile.modelData.relativePath, !tile.modelData.selected)
                        }
                        ToolTip.visible: hover.hovered
                        ToolTip.delay: 600
                        ToolTip.text: tile.modelData.name
                        HoverHandler { id: hover }
                    }
                }
            }
        }
    }

    footer: ToolBar {
        implicitHeight: footerGrid.implicitHeight + 24
        background: Rectangle {
            color: Theme.isGnome ? Theme.palette.window : Theme.contentBackground
            Rectangle { width: parent.width; height: 1; color: Theme.separator }
        }
        GridLayout {
            id: footerGrid
            anchors.fill: parent
            anchors.margins: 12
            columns: 4
            columnSpacing: 10
            rowSpacing: 6
            Label { text: qsTr("To"); color: Theme.secondaryText }
            RowLayout {
                Layout.fillWidth: true
                spacing: 6
                TextField {
                    id: destination
                    Layout.fillWidth: true
                    text: Backup.folder
                    selectByMouse: true
                }
                // capture: the server folder browser (SPEC §8.2, §8.4)
                Button {
                    text: qsTr("Choose…")
                    enabled: !!App.session
                    onClicked: {
                        importFolderPicker.startPath = destination.text
                        importFolderPicker.open()
                    }
                }
            }
            Label { text: qsTr("Album"); color: Theme.secondaryText }
            TextField {
                id: album
                Layout.fillWidth: true
                placeholderText: qsTr("None")
                selectByMouse: true
            }
            CheckBox {
                id: deleteAfter
                Layout.columnSpan: 2
                // capture: not offered for cameras and phones over MTP/PTP
                visible: !Backup.importIsPhone
                text: qsTr("Delete from the device after a verified upload")
            }
            Label {
                Layout.columnSpan: 2
                visible: Backup.importIsPhone
                color: Theme.secondaryText
                font: Theme.smallFont
                text: qsTr("Photos are copied from the device; nothing on it is changed.")
            }
            Label { text: qsTr("Next time"); color: Theme.secondaryText }
            ComboBox {
                id: remember
                Layout.fillWidth: true
                textRole: "text"
                valueRole: "value"
                model: [
                    { value: "ask", text: qsTr("Ask what to do") },
                    { value: "always", text: qsTr("Import new items automatically") },
                    { value: "ignore", text: qsTr("Ignore this device") }
                ]
                Component.onCompleted: currentIndex = Math.max(0, indexOfValue(Backup.deviceChoice(Backup.importDeviceId)))
            }
            Label {
                Layout.columnSpan: 3
                Layout.fillWidth: true
                text: Backup.importProgressText
                color: Theme.secondaryText
                elide: Text.ElideRight
            }
            Button {
                Layout.alignment: Qt.AlignRight
                highlighted: true
                enabled: importWindow.selectedCount > 0 && !Backup.importRunning && !Backup.importScanning
                text: qsTr("Import %n Selected", "", importWindow.selectedCount)
                onClicked: Backup.startImport(destination.text, album.text, deleteAfter.checked, remember.currentValue)
            }
        }
    }

    onClosing: Backup.closeImport()

    CaptureFolderPicker {
        id: importFolderPicker
        parent: Overlay.overlay
        title: qsTr("Import To")
        acceptText: qsTr("Import Here")
        timelineFolders: Backup.timelineFolders
        onChosen: path => destination.text = path
    }
}
