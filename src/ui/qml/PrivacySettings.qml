// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos

/// Settings › Privacy (SPEC §8, Apple §7.25, §8): app lock, lock after, on screen lock, the app PIN, notifications.
ColumnLayout {
    id: privacy
    spacing: Theme.spacingL

    Label {
        text: qsTr("Privacy")
        font: Theme.headingFont
    }

    CheckBox {
        id: lockBox
        text: qsTr("Lock Nextcloud Photos")
        checked: AppLock.enabled
        enabled: !(AppLock.enforced && AppLock.enabled) // server-verify: policy enforce_passcode_lock
        onToggled: {
            if (!AppLock.setEnabled(checked)) {
                // Without the system's authentication a PIN is needed first.
                checked = false
                pinDialog.openSet(true, false)
            }
        }
    }
    Label {
        textFormat: Text.PlainText
        Layout.fillWidth: true
        Layout.leftMargin: 28
        wrapMode: Text.Wrap
        color: Theme.secondaryText
        font: Theme.smallFont
        text: AppLock.systemAuthAvailable
              ? qsTr("Unlock with %1. While locked, no window shows your photos and notifications hide their content.")
                    .arg(AppLock.systemAuthName)
              : qsTr("Unlock with your app PIN. While locked, no window shows your photos and notifications hide their content.")
    }
    // server-verify: policy enforce_passcode_lock.
    Label {
        Layout.fillWidth: true
        Layout.leftMargin: 28
        visible: AppLock.enforced
        wrapMode: Text.Wrap
        font: Theme.smallFont
        text: AppLock.enabled ? qsTr("Your organisation requires the app lock.")
                              : qsTr("Your organisation requires the app lock. Set an app PIN to turn it on.")
    }

    RowLayout {
        Layout.leftMargin: 28
        enabled: AppLock.enabled
        spacing: Theme.spacingXl
        Label { text: qsTr("Lock after") }
        ComboBox {
            id: timeoutBox
            readonly property var seconds: [0, 60, 300, 900]
            model: [qsTr("Immediately"), qsTr("1 minute"), qsTr("5 minutes"), qsTr("15 minutes")]
            currentIndex: Math.max(0, seconds.indexOf(AppLock.timeout))
            onActivated: index => AppLock.timeout = seconds[index]
        }
    }
    Label {
        Layout.fillWidth: true
        Layout.leftMargin: 28
        wrapMode: Text.Wrap
        color: Theme.secondaryText
        font: Theme.smallFont
        text: qsTr("The app locks when all its windows have been minimised or hidden for this long.")
    }
    CheckBox {
        Layout.leftMargin: 28
        visible: AppLock.screenLockDetectable
        enabled: AppLock.enabled
        text: qsTr("Lock when the screen locks")
        checked: AppLock.lockOnScreenLock
        onToggled: AppLock.lockOnScreenLock = checked
    }

    Label {
        Layout.topMargin: Theme.spacingM
        text: qsTr("App PIN")
        font: Theme.sectionFont
    }
    Label {
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        color: Theme.secondaryText
        text: AppLock.systemAuthAvailable
              ? qsTr("Optional: a PIN of this app as another way to unlock.")
              : qsTr("Unlocks the app and the Archive on this computer. Stored only as a protected hash in the system's keychain.")
    }
    RowLayout {
        spacing: Theme.spacingM
        Button {
            text: AppLock.hasPin ? qsTr("Change PIN…") : qsTr("Set PIN…")
            onClicked: pinDialog.openSet(false, false)
        }
        Button {
            visible: AppLock.hasPin
            text: qsTr("Remove PIN")
            enabled: !(AppLock.enforced && !AppLock.systemAuthAvailable) // server-verify: the enforced lock needs it
            onClicked: AppLock.removePin()
        }
        Button {
            visible: AppLock.enabled
            text: qsTr("Lock Now")
            onClicked: AppLock.lockNow()
        }
    }

    Label {
        Layout.topMargin: Theme.spacingM
        text: qsTr("Notifications")
        font: Theme.sectionFont
    }
    CheckBox {
        text: qsTr("Hide photo content in notifications")
        checked: AppLock.hideNotificationContent
        onToggled: AppLock.hideNotificationContent = checked
    }

    PinDialog {
        id: pinDialog
    }
}
