// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos

/// Set Location from Photo… (SPEC-2026-11-27 §7.1 row §16.4.2, Apple §16.4.2 "Place"): pick a photo that has a location (the
/// selection's first, then the library's latest) and give its position to the selected photos, by default only to
/// those without one. Written with core-finish's metadata editor (outbox), with Undo.
Dialog {
    id: dialog
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(parent ? parent.width - 48 : 640, 640)
    height: Math.min(parent ? parent.height - 48 : 540, 540)
    modal: true
    title: qsTr("Set Location from Photo")
    standardButtons: Dialog.Cancel | Dialog.Ok

    required property var fixes
    required property var editor
    property var fileIds: []
    property var candidates: []
    property int picked: -1
    readonly property var pickedPhoto: picked >= 0 && picked < candidates.length ? candidates[picked] : null

    function openFor(ids) {
        fileIds = ids
        candidates = fixes.placeCandidates(ids, 60)
        picked = candidates.length > 0 ? 0 : -1
        onlyMissing.checked = true
        open()
    }
    function apply() {
        if (!pickedPhoto)
            return 0
        return editor.setLocation(fileIds, pickedPhoto.latitude, pickedPhoto.longitude, onlyMissing.checked)
    }

    Component.onCompleted: {
        const ok = standardButton(Dialog.Ok)
        if (ok) {
            ok.text = qsTr("Set Location")
            ok.enabled = Qt.binding(() => !!dialog.pickedPhoto && dialog.editor.available)
        }
    }
    onAccepted: apply()

    ColumnLayout {
        anchors.fill: parent
        spacing: Theme.spacingL
        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: dialog.editor.available ? qsTr("Choose the photo whose place the %n selected item(s) should get.", "", dialog.fileIds.length)
                                          : qsTr("This server cannot change locations (Nextcloud 35 or later is needed).")
        }
        GridView {
            id: grid
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            cellWidth: 112
            cellHeight: 132
            model: dialog.candidates
            ScrollBar.vertical: ScrollBar {}
            delegate: Item {
                id: cell
                required property var modelData
                required property int index
                width: grid.cellWidth
                height: grid.cellHeight
                Rectangle {
                    anchors.fill: parent
                    anchors.margins: 3
                    radius: Theme.radius
                    color: dialog.picked === cell.index ? Theme.selectionFill : "transparent"
                    border.color: dialog.picked === cell.index ? Theme.accent : "transparent"
                    border.width: 2
                }
                Image {
                    id: thumb
                    x: 8; y: 8
                    width: parent.width - 16
                    height: width
                    fillMode: Image.PreserveAspectCrop
                    asynchronous: true
                    sourceSize: Qt.size(192, 192)
                    source: "image://photos/" + cell.modelData.fileId + "/256?etag=" + encodeURIComponent(cell.modelData.etag)
                    Rectangle { anchors.fill: parent; z: -1; color: Theme.placeholder }
                }
                Label {
                    textFormat: Text.PlainText
                    anchors.top: thumb.bottom
                    anchors.topMargin: 2
                    width: parent.width - 8
                    x: 4
                    horizontalAlignment: Text.AlignHCenter
                    elide: Text.ElideRight
                    font: Theme.smallFont
                    color: cell.modelData.inSelection ? Theme.text : Theme.secondaryText
                    text: cell.modelData.place || qsTr("%1, %2").arg(cell.modelData.latitude.toLocaleString(Qt.locale(), "f", 3)).arg(cell.modelData.longitude.toLocaleString(Qt.locale(), "f", 3))
                }
                MouseArea {
                    anchors.fill: parent
                    onClicked: dialog.picked = cell.index
                    onDoubleClicked: { dialog.picked = cell.index; dialog.accept() }
                }
            }
        }
        Label {
            visible: dialog.candidates.length === 0
            color: Theme.secondaryText
            text: qsTr("No photo with a location yet.")
        }
        Label {
            textFormat: Text.PlainText
            visible: !!dialog.pickedPhoto
            color: Theme.secondaryText
            text: dialog.pickedPhoto ? qsTr("%1 · %2, %3").arg(dialog.pickedPhoto.name)
                                           .arg(dialog.pickedPhoto.latitude.toLocaleString(Qt.locale(), "f", 5)).arg(dialog.pickedPhoto.longitude.toLocaleString(Qt.locale(), "f", 5)) : ""
        }
        CheckBox {
            id: onlyMissing
            text: qsTr("Only items without a location")
            checked: true
        }
    }
}
