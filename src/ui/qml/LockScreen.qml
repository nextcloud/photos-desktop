// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// The lock screen (SPEC §10, Apple §8): covers the whole window, above every page, the viewer and dialogs, while the
/// app is locked; nothing of the account shows. Unlocks with the system (Windows Hello, Touch ID / password) or the
/// app PIN.
Popup {
    id: lock

    parent: Overlay.overlay
    x: 0
    y: 0
    width: parent ? parent.width : 0
    height: parent ? parent.height : 0
    z: 10000
    modal: true
    dim: false
    padding: 0
    closePolicy: Popup.NoAutoClose
    visible: AppLock.locked && App.hasAccount
    /// Asks the system once when the lock screen comes up in an active window.
    property bool asked: false

    onVisibleChanged: {
        asked = false
        pinField.text = ""
        if (visible) {
            if (AppLock.hasPin)
                pinField.forceActiveFocus()
            askSoon.restart()
        }
    }

    Timer {
        id: askSoon
        interval: 400
        onTriggered: {
            if (lock.visible && !lock.asked && AppLock.systemAuthAvailable && Window.window && Window.window.active) {
                lock.asked = true
                AppLock.unlock()
            }
        }
    }

    Connections {
        target: AppLock
        function onPinChecked(ok) {
            if (!ok && lock.visible) {
                pinField.text = ""
                pinField.forceActiveFocus()
            }
        }
    }

    background: Rectangle { color: Theme.contentBackground }

    contentItem: Item {
        // linux-polish: the window stays movable and closable in a frameless GNOME window.
        CsdTitleBar {
            anchors.left: parent.left
            anchors.right: parent.right
        }
        ColumnLayout {
            anchors.centerIn: parent
            width: Math.min(parent.width - 48, 360)
            spacing: 14

            Image {
                Layout.alignment: Qt.AlignHCenter
                source: "qrc:/qt/qml/Nextcloud/Photos/icons/app-icon.svg"
                sourceSize: Qt.size(88, 88)
                Accessible.ignored: true
            }
            Label {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                text: qsTr("Nextcloud Photos is locked")
                font: Theme.titleFont
            }
            Label {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                color: Theme.secondaryText
                text: AppLock.systemAuthAvailable
                      ? (AppLock.hasPin ? qsTr("Unlock with %1 or your app PIN.").arg(AppLock.systemAuthName)
                                        : qsTr("Unlock with %1.").arg(AppLock.systemAuthName))
                      : qsTr("Enter your app PIN to unlock.")
            }
            Button {
                Layout.alignment: Qt.AlignHCenter
                visible: AppLock.systemAuthAvailable
                enabled: !AppLock.authenticating
                highlighted: !AppLock.hasPin
                text: qsTr("Unlock")
                icon.name: Theme.iconName("lock")
                icon.source: Theme.iconSource("lock")
                onClicked: AppLock.unlock()
            }
            TextField {
                id: pinField
                Layout.alignment: Qt.AlignHCenter
                Layout.preferredWidth: 240
                visible: AppLock.hasPin
                enabled: !AppLock.authenticating && AppLock.lockoutRemaining === 0
                echoMode: TextInput.Password
                horizontalAlignment: Text.AlignHCenter
                placeholderText: qsTr("App PIN")
                Accessible.name: qsTr("App PIN")
                onAccepted: if (text.length > 0) AppLock.unlockWithPin(text)
            }
            Button {
                Layout.alignment: Qt.AlignHCenter
                visible: AppLock.hasPin
                enabled: pinField.enabled && pinField.text.length > 0
                highlighted: enabled
                text: qsTr("Unlock with PIN")
                onClicked: AppLock.unlockWithPin(pinField.text)
            }
            BusyIndicator {
                Layout.alignment: Qt.AlignHCenter
                visible: AppLock.authenticating
                running: visible
                implicitWidth: 28
                implicitHeight: 28
            }
            Label {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                visible: text.length > 0
                color: Theme.isWindows ? "#c42b1c" : "#e01b24"
                text: AppLock.lockoutRemaining > 0
                      ? qsTr("Too many wrong PINs. Try again in %n second(s).", "", AppLock.lockoutRemaining)
                      : AppLock.message
            }
            Label {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                visible: !AppLock.systemAuthAvailable && !AppLock.hasPin
                color: Theme.secondaryText
                text: qsTr("No way to unlock is set up. Remove the account's data by signing in again.")
            }
        }
    }
}
