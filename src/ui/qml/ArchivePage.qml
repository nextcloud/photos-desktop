// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// The Archive behind authentication (SPEC §7.13, §10; Apple §7.13): every time it is opened, independent of the app
/// lock; it locks again when the app goes to the background or the page is left. The content is the archive grid.
Page {
    id: page

    readonly property var grid: content.item ? content.item.grid : null

    background: Rectangle { color: Theme.contentBackground }

    header: PageHeader {
        visible: !AppLock.archiveUnlocked
        title: qsTr("Archive")
    }

    Loader {
        id: content
        anchors.fill: parent
        active: AppLock.archiveUnlocked
        sourceComponent: CollectionPage {
            title: qsTr("Archive")
            source: "archive"
            emptyText: qsTr("Archived photos are hidden from the library. Archive photos from their menu.")
        }
        onLoaded: window.activeGrid = item.grid
    }

    ColumnLayout {
        anchors.centerIn: parent
        visible: !AppLock.archiveUnlocked
        width: Math.min(parent.width - 48, 420)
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
            text: qsTr("The Archive is locked")
            font: Theme.titleFont
        }
        Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            color: Theme.secondaryText
            text: AppLock.systemAuthAvailable ? qsTr("Unlock it with %1 to see your archived photos.").arg(AppLock.systemAuthName)
                  : AppLock.hasPin ? qsTr("Enter your app PIN to see your archived photos.")
                  : qsTr("Set an app PIN to protect your archived photos on this computer.")
        }
        Button {
            Layout.alignment: Qt.AlignHCenter
            highlighted: true
            enabled: !AppLock.authenticating
            text: AppLock.systemAuthAvailable || AppLock.hasPin ? qsTr("Unlock") : qsTr("Set App PIN…")
            onClicked: AppLock.authenticateArchive()
        }
        Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            visible: text.length > 0
            color: Theme.secondaryText
            text: AppLock.message
        }
    }

    PinDialog {
        id: pinDialog
    }

    Connections {
        target: AppLock
        function onArchivePinRequired() { pinDialog.openArchive() }
        function onArchivePinSetupRequired() { pinDialog.openSet(false, true) }
    }

    Component.onCompleted: AppLock.authenticateArchive()
    Component.onDestruction: AppLock.relockArchive()
}
