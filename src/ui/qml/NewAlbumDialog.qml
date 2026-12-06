// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Dialog {
    id: dialog
    property alias albumName: nameField.text
    /// Photos to add right after creating it ("Add to Album › New Album…").
    property var pendingFileIds: []

    modal: true
    title: qsTr("New Album")
    standardButtons: Dialog.Cancel | Dialog.Ok
    onOpened: {
        nameField.text = ""
        nameField.forceActiveFocus()
    }

    ColumnLayout {
        spacing: Theme.spacingM
        Label { text: qsTr("Name") }
        TextField {
            id: nameField
            Layout.preferredWidth: 340
            placeholderText: qsTr("Summer holidays")
            Accessible.name: qsTr("Name")
            onAccepted: if (text.trim().length > 0) dialog.accept()
        }
        Label {
            visible: dialog.pendingFileIds.length > 0
            text: qsTr("%n item(s) will be added.", "", dialog.pendingFileIds.length)
            color: Theme.secondaryText
            font: Theme.smallFont
        }
    }

    Component.onCompleted: {
        const ok = standardButton(Dialog.Ok)
        if (ok) {
            ok.text = qsTr("Create")
            ok.enabled = Qt.binding(() => nameField.text.trim().length > 0)
        }
    }
    onClosed: if (result !== Dialog.Accepted) pendingFileIds = []
}
