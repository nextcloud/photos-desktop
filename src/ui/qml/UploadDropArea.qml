// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// Files and folders dropped from a file manager (SPEC §6.4): uploaded to the Photos upload folder, and added to
/// `albumId` when set. The app's own photos dragged out of the grid are not taken (they are on the server already).
DropArea {
    id: area

    property string albumId: ""
    property string albumTitle: ""
    /// The tinted frame with its label while files are over the area (pages); off for small targets (sidebar rows).
    property bool showOverlay: true
    property bool accepting: false
    readonly property bool active: containsDrag && accepting

    keys: ["text/uri-list"]

    onEntered: drag => {
        accepting = !!App.session && drag.hasUrls && drag.formats.indexOf("application/x-nextcloud-photos-items") < 0
        if (accepting)
            drag.accept(Qt.CopyAction)
        else
            drag.accepted = false
    }
    onExited: accepting = false
    onDropped: drop => {
        if (!accepting)
            return
        accepting = false
        const urls = []
        for (let i = 0; i < drop.urls.length; ++i) {
            const url = drop.urls[i].toString()
            if (url.startsWith("file:"))
                urls.push(url)
        }
        if (urls.length === 0)
            return
        drop.accept(Qt.CopyAction)
        AppWindow.uploadController.requestUpload(urls, area.albumId) // capture: the Upload dialog (SPEC-2026-11-27 §8.4)
    }

    Rectangle {
        anchors.fill: parent
        anchors.margins: Theme.spacingS
        visible: area.showOverlay && area.active
        radius: Theme.cardRadius
        color: Qt.rgba(Theme.accent.r, Theme.accent.g, Theme.accent.b, 0.10)
        border.color: Theme.accent
        border.width: 2

        Rectangle {
            anchors.centerIn: parent
            width: dropLabel.implicitWidth + 40
            height: dropLabel.implicitHeight + 24
            radius: height / 2
            color: Theme.accentFill // white on it keeps 4.5:1 (on `accent` it is 4.2:1)
            RowLayout {
                id: dropLabel
                anchors.centerIn: parent
                spacing: Theme.spacingM
                Icon { iconId: "upload"; size: 18; color: Theme.textOnAccent }
                Label {
                    textFormat: Text.PlainText
                    color: Theme.textOnAccent
                    font.weight: Font.DemiBold
                    text: area.albumTitle.length > 0 ? qsTr("Upload to “%1”").arg(area.albumTitle)
                                                     : qsTr("Upload to your Nextcloud")
                }
            }
        }
    }
}
