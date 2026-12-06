// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// Adjust Date & Time… and Adjust Location… (SPEC-2026-11-27 §7.1 row §16.4.2, Apple §7.16.3, §16.4.2) for one or many photos:
/// shift by days, hours and minutes or set the first photo's time (the others follow), one place for all or none — typed
/// as coordinates or picked on a map (viewer; tiles only, no place search).
/// Every change can be undone from the message that confirms it.
Item {
    id: root

    function openDate(fileIds) {
        if (!editor.available) { unavailable.open(); return }
        dateDialog.fileIds = fileIds
        dateDialog.info = editor.summary(fileIds)
        dateDialog.open()
    }
    function openLocation(fileIds) {
        if (!editor.available) { unavailable.open(); return }
        locationDialog.fileIds = fileIds
        locationDialog.info = editor.summary(fileIds)
        locationDialog.open()
    }

    /// Automation (smoke tests): "shift <seconds>", "location <lat> <lon>", "remove-location", "undo" on these files.
    Component.onCompleted: AutomationRegistry.register({
        "metadata": argument => String(root.automation(argument, AppWindow.activeGrid ? AppWindow.activeGrid.selectedFileIds() : []))
    })
    function automation(command, fileIds) {
        dateDialog.close()
        locationDialog.close()
        const parts = command.split(" ")
        switch (parts[0]) {
        case "shift": return editor.adjustDate(fileIds, false, parseFloat(parts[1]), 0)
        case "location": return editor.setLocation(fileIds, parseFloat(parts[1]), parseFloat(parts[2]), false)
        case "remove-location": return editor.removeLocation(fileIds)
        case "undo": editor.undo(); return "undone"
        }
        return "unknown"
    }

    MetadataEditor {
        id: editor
        session: App.session
        onChanged: message => Notifier.showMessage(message, editor.canUndo ? qsTr("Undo") : "", editor.canUndo ? () => editor.undo() : null)
    }

    Dialog {
        id: dateDialog
        property var fileIds: []
        property var info: ({})
        readonly property bool setMode: setRadio.checked
        readonly property real shiftSeconds: (sign.currentIndex === 0 ? 1 : -1)
                                             * (days.value * 86400 + hours.value * 3600 + minutes.value * 60)
        readonly property real target: editor.parseDateTime(dateField.text, timeField.text)
        readonly property real delta: setMode ? (isNaN(target) ? NaN : target - (info.first || 0)) : shiftSeconds
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: qsTr("Adjust Date & Time")
        standardButtons: Dialog.Cancel | Dialog.Ok
        onOpened: {
            shiftRadio.checked = true
            days.value = 0; hours.value = 0; minutes.value = 0; sign.currentIndex = 0
            dateField.text = info.firstDate || ""
            timeField.text = info.firstTime || ""
        }
        onAccepted: editor.adjustDate(fileIds, setMode, shiftSeconds, target)
        Component.onCompleted: { const ok = standardButton(Dialog.Ok); if (ok) ok.text = qsTr("Adjust") }

        ColumnLayout {
            width: 420
            spacing: Theme.spacingL
            Label {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: Theme.secondaryText
                text: dateDialog.info.editable === dateDialog.info.count
                      ? qsTr("%n photo(s) selected.", "", dateDialog.info.count || 0)
                      : qsTr("%1 of %2 selected items can be changed (only your own files).").arg(dateDialog.info.editable || 0).arg(dateDialog.info.count || 0)
            }
            RadioButton { id: shiftRadio; text: qsTr("Shift by"); checked: true }
            RowLayout {
                Layout.leftMargin: 28
                enabled: shiftRadio.checked
                spacing: Theme.spacingS
                ComboBox { id: sign; model: [qsTr("Later"), qsTr("Earlier")]; implicitWidth: 100 }
                SpinBox { id: days; from: 0; to: 36500; editable: true; implicitWidth: 90 }
                Label { text: qsTr("days") }
                SpinBox { id: hours; from: 0; to: 23; editable: true; implicitWidth: 76 }
                Label { text: qsTr("h") }
                SpinBox { id: minutes; from: 0; to: 59; editable: true; implicitWidth: 76 }
                Label { text: qsTr("min") }
            }
            RadioButton {
                id: setRadio
                text: (dateDialog.info.editable || 0) > 1 ? qsTr("Set the first photo to") : qsTr("Set to")
            }
            RowLayout {
                Layout.leftMargin: 28
                enabled: setRadio.checked
                spacing: Theme.spacingS
                TextField {
                    id: dateField
                    placeholderText: qsTr("YYYY-MM-DD")
                    Accessible.name: qsTr("Date (year-month-day)")
                    inputMask: "9999-99-99;_"
                    implicitWidth: 120
                }
                TextField {
                    id: timeField
                    placeholderText: qsTr("HH:MM")
                    Accessible.name: qsTr("Time (hours:minutes)")
                    inputMask: "99:99;_"
                    implicitWidth: 70
                }
            }
            Label {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                visible: (dateDialog.info.editable || 0) > 0
                text: isNaN(dateDialog.delta)
                      ? qsTr("Enter a date and a time.")
                      : qsTr("First photo: %1 → %2").arg(App.formatDate(dateDialog.info.first || 0, true))
                                                     .arg(App.formatDate((dateDialog.info.first || 0) + dateDialog.delta, true))
                      + ((dateDialog.info.editable || 0) > 1 ? "\n" + qsTr("The others move by the same amount; the time between them stays.") : "")
                color: Theme.secondaryText
                font: Theme.smallFont
            }
        }
    }

    Dialog {
        id: locationDialog
        property var fileIds: []
        property var info: ({})
        readonly property var position: editor.parsePosition(positionField.text)
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: qsTr("Adjust Location")
        standardButtons: Dialog.Cancel | Dialog.Ok
        onOpened: {
            setPlace.checked = true
            onlyMissing.checked = false
            positionField.text = info.latitude !== undefined ? info.latitude.toFixed(6) + ", " + info.longitude.toFixed(6) : ""
            positionField.forceActiveFocus()
            if (pickerLoader.item)
                pickerLoader.centerOnPosition()
        }
        onAccepted: {
            if (removePlace.checked)
                editor.removeLocation(fileIds)
            else if (position)
                editor.setLocation(fileIds, position[0], position[1], onlyMissing.checked)
        }
        Component.onCompleted: { const ok = standardButton(Dialog.Ok); if (ok) ok.text = qsTr("Adjust") }

        ColumnLayout {
            width: 480
            spacing: Theme.spacingL
            Label {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: Theme.secondaryText
                //: %1 is "3 photos selected", %2 is "2 with a location": two facts about the selection in one line
                text: qsTr("%1 · %2").arg(qsTr("%n photo(s) selected", "", locationDialog.info.count || 0))
                                     .arg(qsTr("%n with a location", "", locationDialog.info.located || 0))
            }
            RadioButton { id: setPlace; text: qsTr("Set the location"); checked: true }
            TextField {
                id: positionField
                Layout.fillWidth: true
                Layout.leftMargin: 28
                enabled: setPlace.checked
                placeholderText: qsTr("Latitude, longitude – for example 48.8584, 2.2945")
                Accessible.name: placeholderText
                onAccepted: if (locationDialog.position) locationDialog.accept()
                // A typed or pasted position moves the map there.
                onTextEdited: if (locationDialog.position) pickerLoader.centerOnPosition()
            }
            // viewer: or click the place on the map (drag to move it, wheel to zoom); it writes the field above.
            Loader {
                id: pickerLoader
                Layout.fillWidth: true
                Layout.leftMargin: 28
                Layout.preferredHeight: 260
                active: locationDialog.visible
                enabled: setPlace.checked
                opacity: enabled ? 1 : 0.5
                function centerOnPosition() {
                    if (!item)
                        return
                    if (locationDialog.position)
                        item.picker.centerOnPin(Math.max(item.picker.map.zoomLevel, 13))
                    else
                        item.picker.map.zoomLevel = 2
                }
                onLoaded: centerOnPosition()
                sourceComponent: Rectangle {
                    readonly property alias picker: picker
                    radius: Theme.radius
                    color: "transparent"
                    border.color: Theme.separator
                    clip: true
                    PlaceMap {
                        id: picker
                        anchors.fill: parent
                        anchors.margins: 1
                        interactive: true
                        zoomLevel: 2
                        latitude: locationDialog.position ? locationDialog.position[0] : NaN
                        longitude: locationDialog.position ? locationDialog.position[1] : NaN
                        onPicked: (latitude, longitude) => {
                            setPlace.checked = true
                            positionField.text = latitude.toFixed(6) + ", " + longitude.toFixed(6)
                        }
                    }
                }
            }
            Label {
                Layout.fillWidth: true
                Layout.leftMargin: 28
                visible: setPlace.checked
                wrapMode: Text.Wrap
                text: qsTr("Click the map to place the photos there, or drag the pin.")
                color: Theme.tertiaryText
                font: Theme.smallFont
            }
            Label {
                textFormat: Text.PlainText
                Layout.leftMargin: 28
                visible: setPlace.checked && positionField.text.length > 0
                text: locationDialog.position ? qsTr("%1° %2, %3° %4").arg(Math.abs(locationDialog.position[0]).toLocaleString(Qt.locale(), "f", 5))
                                                    .arg(locationDialog.position[0] >= 0 ? qsTr("N") : qsTr("S"))
                                                    .arg(Math.abs(locationDialog.position[1]).toLocaleString(Qt.locale(), "f", 5))
                                                    .arg(locationDialog.position[1] >= 0 ? qsTr("E") : qsTr("W"))
                                              : qsTr("Not a position. Paste coordinates from a map, for example from OpenStreetMap.")
                color: locationDialog.position ? Theme.secondaryText : Theme.danger
                font: Theme.smallFont
            }
            CheckBox {
                id: onlyMissing
                Layout.leftMargin: 24
                enabled: setPlace.checked
                text: qsTr("Only photos without a location")
            }
            RadioButton { id: removePlace; text: qsTr("Remove the location") }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("The place name is looked up again by your server.")
                color: Theme.tertiaryText
                font: Theme.smallFont
            }
        }
    }

    Dialog {
        id: unavailable
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: qsTr("Needs a newer server")
        standardButtons: Dialog.Ok
        Label {
            width: 380
            wrapMode: Text.Wrap
            text: qsTr("Changing the date and location of photos needs Nextcloud 35 or later on your server.")
        }
    }
}
