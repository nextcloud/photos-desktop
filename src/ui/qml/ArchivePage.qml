// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import Nextcloud.Photos

/// The Archive behind authentication (SPEC §7.13, §8; Apple §7.13): every time it is opened, independent of the app
/// lock; it locks again when the app goes to the background or the page is left. The content is the archive grid.
Page {
    id: page

    readonly property var grid: content.item ? content.item.grid : null

    background: Rectangle { color: Theme.contentBackground }

    header: PageHeader {
        visible: !AppLock.archiveUnlocked
        //: Noun, page title: the place for photos hidden from the library
        title: qsTr("Archive")
    }

    Loader {
        id: content
        anchors.fill: parent
        active: AppLock.archiveUnlocked
        sourceComponent: CollectionPage {
            //: Noun, page title: the place for photos hidden from the library
            title: qsTr("Archive")
            source: "archive"
            emptyText: qsTr("Archived photos are hidden from the library. Archive photos from their menu.")
        }
        onLoaded: AppWindow.activeGrid = item.grid
    }

    ProtectedGate {
        anchors.centerIn: parent
        width: Math.min(parent.width - 48, 420)
        heading: qsTr("The Archive is locked")
        systemText: qsTr("Unlock it with %1 to see your archived photos.")
        pinText: qsTr("Enter your app PIN to see your archived photos.")
        setupText: qsTr("Set an app PIN to protect your archived photos on this computer.")
        reason: qsTr("open the Archive")
        pinTitle: qsTr("Open the Archive")
        pinTextInDialog: qsTr("Enter your app PIN to show the Archive.")
    }
}
