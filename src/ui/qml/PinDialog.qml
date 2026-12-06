// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos

/// Setting the app PIN (twice) or entering it for the Archive (SPEC §8): at least 6 digits or characters; wrong tries
/// lock out for a while.
Dialog {
    id: dialog

    /// "set" or "archive".
    property string mode: "set"
    /// Turn the app lock on once the PIN is saved.
    property bool enableLockAfter: false
    /// Open the Archive once the PIN is saved (its first visit on Linux).
    property bool unlockArchiveAfter: false
    /// What the PIN opens in "archive" mode: its title and text (Recently Deleted uses the same gate).
    property string archiveTitle: qsTr("Open the Archive")
    property string archiveText: qsTr("Enter your app PIN to show the Archive.")
    signal finished(bool ok)

    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    width: Math.min(420, parent ? parent.width - 48 : 420)
    title: mode === "set" ? (AppLock.hasPin ? qsTr("Change App PIN") : qsTr("Set App PIN")) : archiveTitle
    closePolicy: Popup.CloseOnEscape

    function openSet(enableLock, unlockArchive) {
        mode = "set"
        enableLockAfter = !!enableLock
        unlockArchiveAfter = !!unlockArchive
        open()
    }
    function openArchive() {
        mode = "archive"
        enableLockAfter = false
        unlockArchiveAfter = false
        open()
    }

    onOpened: {
        first.text = ""
        second.text = ""
        problem.text = ""
        first.forceActiveFocus()
    }

    // The dialog stays open until the PIN was checked or saved.
    function submit() {
        if (mode === "set") {
            if (!AppLock.isAcceptablePin(first.text)) {
                problem.text = qsTr("Use at least 6 digits or characters.")
                return
            }
            if (first.text !== second.text) {
                problem.text = qsTr("The PINs are not the same.")
                return
            }
            pending = first.text
            AppLock.setPin(first.text)
        } else {
            AppLock.unlockArchiveWithPin(first.text)
        }
    }
    property string pending

    Connections {
        target: AppLock
        enabled: dialog.visible
        function onPinSaved(ok) {
            if (!ok) {
                problem.text = AppLock.message
                return
            }
            if (dialog.enableLockAfter)
                AppLock.setEnabled(true)
            if (dialog.unlockArchiveAfter)
                AppLock.unlockArchiveWithPin(dialog.pending)
            dialog.pending = ""
            dialog.close()
            dialog.finished(true)
        }
        function onPinChecked(ok) {
            if (dialog.mode !== "archive")
                return
            if (ok) {
                dialog.close()
                dialog.finished(true)
            } else {
                first.text = ""
                problem.text = AppLock.message
            }
        }
    }

    // Plain buttons, not a DialogButtonBox: the dialog must stay open until the PIN was checked or saved.
    footer: Item {
        implicitHeight: buttons.implicitHeight + 24
        RowLayout {
            id: buttons
            anchors.right: parent.right
            anchors.rightMargin: Theme.spacingXl
            anchors.verticalCenter: parent.verticalCenter
            spacing: Theme.spacingM
            Button {
                text: qsTr("Cancel")
                onClicked: { dialog.close(); dialog.finished(false) }
            }
            Button {
                text: dialog.mode === "set" ? qsTr("Save") : qsTr("Open")
                highlighted: enabled
                enabled: !AppLock.authenticating && AppLock.lockoutRemaining === 0
                onClicked: dialog.submit()
            }
        }
    }

    ColumnLayout {
        width: dialog.availableWidth
        spacing: Theme.spacingM
        Label {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: dialog.mode === "set"
                  ? qsTr("The PIN unlocks Nextcloud Photos and the Archive on this computer. Use at least 6 digits or characters.")
                  : dialog.archiveText
        }
        TextField {
            id: first
            Layout.fillWidth: true
            echoMode: TextInput.Password
            placeholderText: dialog.mode === "set" ? qsTr("New PIN") : qsTr("App PIN")
            Accessible.name: placeholderText
            placeholderTextColor: Theme.secondaryText // Fusion's placeholder colour (Qt 6.10) is 2:1 here
            enabled: AppLock.lockoutRemaining === 0
            onAccepted: dialog.mode === "set" ? second.forceActiveFocus() : dialog.submit()
        }
        TextField {
            id: second
            Layout.fillWidth: true
            visible: dialog.mode === "set"
            echoMode: TextInput.Password
            placeholderText: qsTr("Repeat the PIN")
            Accessible.name: placeholderText
            placeholderTextColor: Theme.secondaryText
            onAccepted: dialog.submit()
        }
        Label {
            id: problem
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            visible: text.length > 0 || AppLock.lockoutRemaining > 0
            color: Theme.danger
            text: ""
        }
        Label {
            Layout.fillWidth: true
            visible: AppLock.lockoutRemaining > 0
            wrapMode: Text.Wrap
            color: Theme.secondaryText
            text: qsTr("Too many wrong PINs. Try again in %n second(s).", "", AppLock.lockoutRemaining)
        }
        BusyIndicator {
            Layout.alignment: Qt.AlignHCenter
            visible: AppLock.authenticating
            running: visible
            implicitWidth: 24
            implicitHeight: 24
        }
    }
}
