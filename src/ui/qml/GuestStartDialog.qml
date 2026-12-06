// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// "Guest Mode…" (Apple §16.8 adapted from Apple §16.8.3): which albums a guest may see, what a guest can and cannot
/// do, and a warning when nothing (system authentication or an app PIN) can protect the end of the mode.
Dialog {
    id: dialog

    property var chosen: ({})
    signal startRequested(var ids, var titles)

    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    width: Math.min(520, parent ? parent.width - 48 : 520)
    height: Math.min(560, parent ? parent.height - 48 : 560)
    title: qsTr("Guest Mode")
    standardButtons: Dialog.Cancel | Dialog.Ok

    /// Preselects the album of the page shown.
    function prepare(page) {
        const preset = {}
        if (page && page.albumId && page.albumId.length > 0)
            preset[page.albumId] = page.album && page.album.title ? page.album.title : page.albumId
        chosen = preset
    }
    function toggle(albumId, title, on) {
        const next = Object.assign({}, chosen)
        if (on)
            next[albumId] = title
        else
            delete next[albumId]
        chosen = next
    }

    Component.onCompleted: {
        const ok = standardButton(Dialog.Ok)
        if (ok) {
            ok.text = qsTr("Start Guest Mode")
            ok.enabled = Qt.binding(() => Object.keys(dialog.chosen).length > 0)
        }
    }
    // linux-pass: albums are only synced once the Albums page was shown; a fresh profile showed an empty list here.
    onAboutToShow: if (App.session) App.session.refreshAlbums(false)
    onAccepted: {
        const ids = Object.keys(chosen)
        if (ids.length > 0)
            startRequested(ids, ids.map(id => chosen[id]))
    }

    AlbumModel {
        id: albums
        session: App.session
        kind: "all"
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 10

        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: qsTr("A guest sees only the albums you choose, full screen: photos, videos and a slideshow. No sharing, deleting, editing, favourites, info, other albums, search or settings.")
        }
        Label {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            font: Theme.smallFont
            color: GuestMode.protectedExit ? Theme.secondaryText : (Theme.isWindows ? "#c42b1c" : "#e01b24")
            text: GuestMode.protectedExit
                  ? (AppLock.systemAuthAvailable ? qsTr("Ending Guest Mode asks for %1.").arg(AppLock.systemAuthName)
                                                 : qsTr("Ending Guest Mode asks for your app PIN."))
                  : qsTr("Nothing protects Guest Mode on this computer: anyone can end it. Set an app PIN in Settings › Privacy first.")
        }
        Label {
            text: qsTr("Albums")
            font: Theme.sectionFont
        }
        ScrollView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            ListView {
                model: albums
                delegate: CheckDelegate {
                    required property string albumId
                    required property string title
                    required property int itemCount
                    width: ListView.view.width
                    text: title + "  ·  " + qsTr("%n item(s)", "", itemCount)
                    checked: dialog.chosen[albumId] !== undefined
                    onToggled: dialog.toggle(albumId, title, checked)
                }
            }
        }
    }
}
