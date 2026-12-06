// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// Apply a preset's look to the selected photos (SPEC §7.15, EDIT-FORMAT §5): each keeps its crop, turns and removed
/// objects; RAW settings go only to photos developed from RAW. Shows its progress and can be stopped.
Dialog {
    id: dialog

    property var fileIds: []
    readonly property var presets: App.session && App.session.edits ? App.session.edits.presets : null
    readonly property bool running: !!presets && presets.batchRunning

    function openFor(ids) {
        fileIds = ids
        open()
    }

    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    title: qsTr("Apply Preset")
    closePolicy: running ? Popup.NoAutoClose : Popup.CloseOnEscape
    onOpened: if (presets) presets.sync()

    ColumnLayout {
        spacing: Theme.spacingL
        width: 360
        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: qsTr("The look of the preset replaces the look of %n photo(s). Their crop and turns stay.", "", dialog.fileIds.length)
        }
        ComboBox {
            id: presetBox
            Layout.fillWidth: true
            enabled: !dialog.running
            model: dialog.presets ? dialog.presets.presets : []
            textRole: "name"
            valueRole: "id"
        }
        ProgressBar {
            Layout.fillWidth: true
            visible: dialog.running
            from: 0
            to: dialog.presets ? Math.max(1, dialog.presets.batchTotal) : 1
            value: dialog.presets ? dialog.presets.batchDone : 0
        }
        Label {
            textFormat: Text.PlainText
            visible: dialog.running
            text: dialog.presets ? qsTr("%1 of %2").arg(dialog.presets.batchDone).arg(dialog.presets.batchTotal) : ""
            color: Theme.secondaryText
            font: Theme.smallFont
        }
    }

    // d8-quality: the platform's button order (Apply at the trailing end on the Mac and GNOME, Cancel last on Windows and
    // KDE) with Apply in the accept role; wrapped in an Item so the Dialog does not close on "accepted" while the batch
    // runs (it closes itself when the batch has finished).
    footer: Item {
        implicitWidth: buttons.implicitWidth
        implicitHeight: buttons.implicitHeight
        DialogButtonBox {
            id: buttons
            anchors.fill: parent
            Button {
                text: dialog.running ? qsTr("Stop") : qsTr("Cancel")
                DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
            }
            Button {
                //: Button: applies the chosen edits to the selected photos
                text: qsTr("Apply")
                enabled: !dialog.running && presetBox.currentIndex >= 0 && dialog.fileIds.length > 0
                highlighted: enabled
                DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
            }
            onAccepted: dialog.presets.applyToPhotos(presetBox.currentValue, dialog.fileIds)
            onRejected: {
                if (dialog.running)
                    dialog.presets.cancelBatch()
                dialog.close()
            }
        }
    }

    Connections {
        target: dialog.presets
        function onBatchFinished(count) {
            if (!dialog.opened)
                return
            dialog.close()
            Notifier.showMessage(qsTr("Preset applied to %n photo(s).", "", count))
        }
    }
}
