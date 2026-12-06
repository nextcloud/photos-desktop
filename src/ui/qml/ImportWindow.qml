// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// Import from a camera, memory card or phone (SPEC §7.18): the device's photos and videos grouped by day, marked New,
/// Already on your Nextcloud or Imported before; destination and optional album; "Delete from the device after a
/// verified upload"; what to do the next time this device is connected.
ApplicationWindow {
    id: importWindow
    // Right-to-left languages: the whole window mirrors (SPEC §9.2); Icon mirrors the arrows that say a direction.
    LayoutMirroring.enabled: Application.layoutDirection === Qt.RightToLeft
    LayoutMirroring.childrenInherit: true
    width: 980
    height: 720
    minimumWidth: 640
    minimumHeight: 480
    title: Backup.importDeviceLabel.length > 0 ? qsTr("Import from %1").arg(Backup.importDeviceLabel) : qsTr("Import from Device")
    color: csdChrome.radius > 0 ? "transparent" : Theme.contentBackground
    // linux-polish: frameless on GNOME, where the PageHeader is the header bar (client-side decorations).
    flags: Csd.enabled ? (Qt.Window | Qt.FramelessWindowHint) : Qt.Window
    CsdWindowChrome { id: csdChrome }

    header: PageHeader {
        cornerRadius: csdChrome.radius // linux-polish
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

    // photographer: culling keys in the import (SPEC §7.18, Apple §15.2) on the tile under the pointer or clicked last:
    // P and 1–5 select it, X deselects it; the marks are given to the files once they are on the server.
    property string cullPath: ""
    function cullKey(text) {
        if (cullPath.length === 0 || !AppWindow.cull)
            return false
        const mark = AppWindow.cull.actions.importKey(Backup.importDeviceId, cullPath, text)
        const key = text.toLowerCase()
        if (key === "x")
            Backup.setImportSelected(cullPath, false)
        else if (key === "p" || (key >= "1" && key <= "5"))
            Backup.setImportSelected(cullPath, true)
        importHud.show(mark.length > 0 ? mark : qsTr("No Mark"))
        return true
    }

    ListView {
        id: days
        anchors.fill: parent
        anchors.margins: Theme.margin
        clip: true
        focus: true
        Keys.onPressed: event => {
            if (AppWindow.cull && AppWindow.cull.actions.isCullingKey(event.text, event.modifiers) && importWindow.cullKey(event.text))
                event.accepted = true
        }
        spacing: Theme.spacingXxl
        model: Backup.importDays
        ScrollBar.vertical: ScrollBar {}
        delegate: ColumnLayout {
            id: columnDelegate
            required property var modelData
            width: days.width
            spacing: Theme.spacingS
            Label {
                textFormat: Text.PlainText
                text: columnDelegate.modelData.title
                font: Theme.sectionFont
            }
            Flow {
                Layout.fillWidth: true
                spacing: Theme.spacingXs
                Repeater {
                    model: columnDelegate.modelData.items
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
                            anchors.margins: Theme.spacingXs
                            height: 20
                            width: markLabel.implicitWidth + 12
                            radius: 10
                            color: Theme.scrim
                            Label {
                                id: markLabel
                                textFormat: Text.PlainText
                                anchors.centerIn: parent
                                color: Theme.overlayText
                                font: Theme.smallFont
                                text: tile.modelData.mark === "importedBefore" ? qsTr("Imported before") : qsTr("On your Nextcloud")
                            }
                        }
                        Rectangle {
                            visible: tile.modelData.mark === "new"
                            anchors.left: parent.left
                            anchors.top: parent.top
                            anchors.margins: Theme.spacingXs
                            height: 18
                            width: newLabel.implicitWidth + 10
                            radius: 9
                            color: Theme.accentFill // d8-quality: contrast
                            Label { id: newLabel; anchors.centerIn: parent; color: Theme.textOnAccent; font: Theme.smallFont; text: qsTr("New") }
                        }
                        // photographer: the culling mark given here.
                        Label {
                            textFormat: Text.PlainText
                            readonly property string markText: {
                                if (!AppWindow.cull)
                                    return ""
                                void AppWindow.cull.actions.revision
                                return AppWindow.cull.actions.importMarkText(Backup.importDeviceId, tile.modelData.relativePath)
                            }
                            visible: markText.length > 0
                            anchors.horizontalCenter: parent.horizontalCenter
                            anchors.bottom: parent.bottom
                            anchors.bottomMargin: 28
                            text: markText
                            color: Theme.overlayStar
                            padding: 3
                            background: Rectangle { radius: Theme.badgeRadius; color: Theme.scrim }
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
                            anchors.margins: Theme.spacingS
                            iconId: "video"
                            size: 14
                            color: Theme.overlayText
                        }
                        MouseArea {
                            anchors.fill: parent
                            z: -1
                            onClicked: {
                                Backup.setImportSelected(tile.modelData.relativePath, !tile.modelData.selected)
                                importWindow.cullPath = tile.modelData.relativePath // photographer
                                days.forceActiveFocus()
                            }
                        }
                        ToolTip.visible: hover.hovered
                        ToolTip.delay: 600
                        ToolTip.text: tile.modelData.name
                        HoverHandler {
                            id: hover
                            onHoveredChanged: if (hovered) importWindow.cullPath = tile.modelData.relativePath // photographer
                        }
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
            anchors.margins: Theme.spacingXl
            columns: 4
            columnSpacing: Theme.spacingL
            rowSpacing: Theme.spacingS
            //: Label before the destination folder of an import ("To: /Photos/Camera")
            Label { text: qsTr("To"); color: Theme.secondaryText }
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.spacingS
                TextField {
                    id: destination
                    Layout.fillWidth: true
                    text: Backup.folder
                    selectByMouse: true
                }
                // capture: the server folder browser (SPEC §7.18, SPEC-2026-11-27 §8.4)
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
                //: Placeholder: no album chosen
                placeholderText: qsTr("None")
                Accessible.name: placeholderText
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
                textFormat: Text.PlainText
                Layout.columnSpan: 3
                Layout.fillWidth: true
                text: Backup.importProgressText
                color: Theme.secondaryText
                elide: Text.ElideRight
            }
            Button {
                Layout.alignment: Qt.AlignRight
                highlighted: enabled
                enabled: importWindow.selectedCount > 0 && !Backup.importRunning && !Backup.importScanning
                text: qsTr("Import %n Selected", "", importWindow.selectedCount)
                onClicked: Backup.startImport(destination.text, album.text, deleteAfter.checked, remember.currentValue)
            }
        }
    }

    CullHud { id: importHud; z: 5 } // photographer

    onClosing: {
        Backup.closeImport()
        if (AppWindow.cull)
            AppWindow.cull.actions.applyPendingMarks() // photographer
    }

    CaptureFolderPicker {
        id: importFolderPicker
        parent: Overlay.overlay
        title: qsTr("Import To")
        acceptText: qsTr("Import Here")
        timelineFolders: Backup.timelineFolders
        onChosen: path => destination.text = path
    }

    // Messages about this window show in it (Notifier.qml).
    MessageBanner {
        id: windowBanner
        z: 20
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 24
        Component.onCompleted: Notifier.add(windowBanner)
        Component.onDestruction: Notifier.remove(windowBanner)
    }

    // Reachable from the tray while the app is locked: the lock screen covers this window too (SPEC §8).
    LockScreen {}
}
