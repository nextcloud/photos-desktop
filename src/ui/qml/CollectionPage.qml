// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// A grid of one collection: favourites, an album, a place, the archive, search results.
Page {
    id: page

    property string source: "timeline"
    property string key
    property bool favoritesOnly: false
    property bool sectionHeaders: true
    property string emptyText: ""
    property string note: "" // a fixed part of the subtitle (Recently Added: "Last 30 days")
    property string albumId: ""
    property string placeName: ""
    property bool isSearch: false
    property alias grid: gridView.grid

    readonly property var album: albumId.length > 0 && App.session ? App.session.album(albumId) : ({})
    // share-offline: the album or place kept offline (SPEC §7.19).
    readonly property string offlinePinId: !App.session ? ""
                                           : albumId.length > 0 ? App.session.offline.albumPinId(albumId)
                                           : placeName.length > 0 ? App.session.offline.placePinId(placeName) : ""
    readonly property bool isOffline: offlinePinId.length > 0 && App.session.offline.pinned.indexOf(offlinePinId) >= 0
    function openShareDialog() {
        if (albumId.length > 0 && !album.isShared)
            shareDialog.open()
    }
    function toggleOffline() {
        if (isOffline)
            App.session.offline.unpin(offlinePinId)
        else if (albumId.length > 0)
            App.session.offline.pinAlbum(albumId, album.title || title)
        else
            App.session.offline.pinPlace(placeName)
    }

    background: Rectangle { color: Theme.contentBackground }

    MediaModel {
        id: media
        session: App.session
        source: page.source
        key: page.key
        favoritesOnly: page.favoritesOnly
    }

    Connections {
        target: media
        function onCountChanged() {
            if (page.albumId.length > 0)
                page.albumChanged()
        }
    }

    header: PageHeader {
        // delight-a: the album's cover colour as a wash (Apple §16.8).
        wash: page.albumId.length > 0 && page.album.cover ? AmbientLook.headerWash(AmbientLook.blurhash(page.album.cover), Theme.dark)
                                                            : "transparent"
        title: page.album.title || page.title
        showBack: StackView.view && StackView.view.depth > 1
        onBackClicked: StackView.view.pop()
        subtitle: {
            const parts = []
            if (page.note.length > 0)
                parts.push(page.note)
            if (page.album.isShared && page.album.ownerDisplayName)
                parts.push(qsTr("Shared by %1").arg(page.album.ownerDisplayName))
            if (page.album.location)
                parts.push(page.album.location)
            if (page.album.collaborators && page.album.collaborators.length > 0)
                //: Adjective in an album's subtitle: this album is shared with others
                parts.push(qsTr("Shared"))
            if (page.isOffline)
                parts.push(qsTr("Available offline"))
            if (media.loaded)
                parts.push(qsTr("%n item(s)", "", media.count))
            return parts.join(" · ")
        }

        // Upload into this album, and the uploads while they run (feat/qt-upload)
        TransfersButton {}
        HeaderButton {
            text: qsTr("Upload to Album…")
            iconId: "upload"
            visible: page.albumId.length > 0 && !page.album.isShared
            onClicked: AppWindow.uploadController.chooseFiles(page.albumId)
        }
        // delight-a: Add from Phone (SPEC-2026-11-27 §8.9)
        HeaderButton {
            text: qsTr("Add from Phone…")
            iconId: "phone"
            visible: page.albumId.length > 0 && !page.album.isShared && Commands.all.addFromPhone.enabled
            onClicked: Commands.all.addFromPhone.trigger()
        }
        // share-offline
        HeaderButton {
            text: qsTr("Share…")
            iconId: "share"
            primary: true
            visible: page.albumId.length > 0 && !page.album.isShared && !!App.session && !!App.session.features.photosDAV
            onClicked: shareDialog.open()
        }
        HeaderButton {
            text: page.isOffline ? qsTr("Remove Offline Copy") : qsTr("Make Available Offline")
            iconId: "available-offline"
            checkable: true
            checked: page.isOffline
            visible: page.offlinePinId.length > 0
            onClicked: page.toggleOffline()
        }
        // create-finish: a collage of the album's best photos with its title (Apple §15.8.3).
        HeaderButton {
            text: qsTr("Create Collage…")
            iconId: "collage"
            visible: page.albumId.length > 0
            enabled: media.count > 0
            onClicked: {
                const indices = []
                for (let i = 0; i < media.count; ++i)
                    indices.push(i)
                Navigator.openDelightPage("CollagePage.qml", { fileIds: media.fileIds(indices), cardTitle: page.album.title || page.title })
            }
        }
        HeaderButton {
            text: qsTr("Rename Album…")
            iconId: "edit"
            visible: page.albumId.length > 0 && !page.album.isShared
            onClicked: renameDialog.open()
        }
        HeaderButton {
            text: page.album.isShared ? qsTr("Leave Album…") : qsTr("Delete Album…")
            iconId: "trash"
            visible: page.albumId.length > 0
            onClicked: deleteAlbumDialog.open()
        }
        HeaderButton {
            text: qsTr("Zoom Out")
            iconId: "zoom-out"
            shortcut: "Ctrl+-"
            onClicked: gridView.grid.zoomOut()
        }
        HeaderButton {
            text: qsTr("Zoom In")
            iconId: "zoom-in"
            shortcut: "Ctrl++"
            onClicked: gridView.grid.zoomIn()
        }
    }

    PhotoGridView {
        id: gridView
        anchors.fill: parent
        model: media
        sectionHeaders: page.sectionHeaders
        albumId: page.album.isShared ? "" : page.albumId
        emptyTitle: page.isSearch ? (page.key.length > 0 ? qsTr("No results for “%1”").arg(page.key) : qsTr("Search your photos"))
                                  : qsTr("Nothing here yet")
        emptyText: page.isSearch ? qsTr("Search finds file names, places, folders and descriptions.") : page.emptyText
    }

    Component.onCompleted: {
        if (App.session) {
            if (albumId.length > 0) {
                App.session.refreshAlbum(albumId, false)
                App.session.noteAlbumOpened(albumId) // d8-quality: its photos stay in the cache longer (Apple §18.2.2)
            }
            if (placeName.length > 0)
                App.session.refreshPlace(placeName)
        }
        gridView.grid.forceActiveFocus()
    }

    AlbumShareDialog {
        id: shareDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        albumId: page.albumId
    }

    Dialog {
        id: renameDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: qsTr("Rename Album")
        standardButtons: Dialog.Cancel | Dialog.Ok
        onOpened: { nameField.text = page.album.title || ""; nameField.selectAll(); nameField.forceActiveFocus() }
        TextField {
            id: nameField
            width: 320
            onAccepted: renameDialog.accept()
        }
        onAccepted: {
            const name = nameField.text.trim()
            if (name.length > 0 && name !== page.album.title) {
                App.session.renameAlbum(page.albumId, name)
                page.albumId = "own:" + name.replace("/", "-")
                page.key = page.albumId
            }
        }
    }

    Dialog {
        id: deleteAlbumDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: page.album.isShared ? qsTr("Leave “%1”?").arg(page.album.title) : qsTr("Delete “%1”?").arg(page.album.title)
        standardButtons: Dialog.Cancel | Dialog.Ok
        Label {
            width: 360
            wrapMode: Text.Wrap
            text: page.album.isShared ? qsTr("The album stays with its owner; you no longer see it.")
                                      : qsTr("The photos in it stay in your library; only the album is deleted.")
        }
        onAccepted: {
            App.session.deleteAlbum(page.albumId)
            if (page.StackView.view && page.StackView.view.depth > 1)
                page.StackView.view.pop()
            else
                Navigator.navigate("albums")
        }
    }
}
