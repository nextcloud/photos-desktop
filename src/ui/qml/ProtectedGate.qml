// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// The authentication in front of the Archive and Recently Deleted (SPEC §7.13, §10; Apple §7.13): asked every time the
/// page is opened, independent of the app lock; locks again when the app goes to the background or the page is left.
/// The page shows its content only while `AppLock.archiveUnlocked`.
ColumnLayout {
    id: gate

    property string heading
    /// "%1" is the name of the system's authentication (Touch ID, Windows Hello, …).
    property string systemText
    property string pinText
    property string setupText
    /// The reason in the system's prompt ("… wants to open the Archive").
    property string reason
    property string pinTitle
    property string pinTextInDialog

    visible: !AppLock.archiveUnlocked
    spacing: 10

    Icon {
        Layout.alignment: Qt.AlignHCenter
        iconId: "lock"
        size: 56
        color: Theme.tertiaryText
    }
    Label {
        Layout.fillWidth: true
        horizontalAlignment: Text.AlignHCenter
        textFormat: Text.PlainText
        text: gate.heading
        font: Theme.titleFont
    }
    Label {
        Layout.fillWidth: true
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.Wrap
        textFormat: Text.PlainText
        color: Theme.secondaryText
        text: AppLock.systemAuthAvailable ? gate.systemText.arg(AppLock.systemAuthName)
              : AppLock.hasPin ? gate.pinText : gate.setupText
    }
    Button {
        Layout.alignment: Qt.AlignHCenter
        highlighted: enabled
        enabled: !AppLock.authenticating
        text: AppLock.systemAuthAvailable || AppLock.hasPin ? qsTr("Unlock") : qsTr("Set App PIN…")
        onClicked: AppLock.authenticateArchive(gate.reason)
    }
    Label {
        Layout.fillWidth: true
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.Wrap
        textFormat: Text.PlainText
        visible: text.length > 0
        color: Theme.secondaryText
        text: AppLock.message
    }

    PinDialog {
        id: pinDialog
        archiveTitle: gate.pinTitle
        archiveText: gate.pinTextInDialog
    }

    Connections {
        target: AppLock
        function onArchivePinRequired() { pinDialog.openArchive() }
        function onArchivePinSetupRequired() { pinDialog.openSet(false, true) }
    }

    Component.onCompleted: AppLock.authenticateArchive(gate.reason)
    Component.onDestruction: AppLock.relockArchive()
}
