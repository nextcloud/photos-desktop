// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// A smart album (Apple SR-5, §16.4): its saved search or rule, live. create-finish: shared with the user's other
/// devices through `/.nextcloud-photos/smart-albums.json`.
Page {
    id: page

    property string smartAlbumId
    property alias grid: gridView.grid
    property var info: ({})

    background: Rectangle { color: Theme.contentBackground }

    SmartAlbumModel {
        id: smartAlbums
        session: App.session
    }
    Connections {
        target: smartAlbums
        function onModelReset() { page.info = smartAlbums.get(page.smartAlbumId) }
    }
    Component.onCompleted: {
        info = smartAlbums.get(smartAlbumId)
        gridView.grid.forceActiveFocus()
    }

    MediaModel {
        id: media
        session: App.session
        source: "query"
        key: page.info.filtersJson || ""
    }

    header: PageHeader {
        title: page.info.name || qsTr("Smart Album")
        subtitle: [page.info.summary || "", media.loaded ? qsTr("%n item(s)", "", media.count) : ""]
                  .filter(s => s.length > 0).join(" · ")
        // organize: the rule builder (Apple §16.4.1)
        HeaderButton {
            text: qsTr("Edit Rules…")
            iconId: "smart-album"
            primary: true
            onClicked: AppWindow.organize.editSmartAlbum(page.smartAlbumId)
        }
        HeaderButton {
            text: qsTr("Edit Search")
            iconId: "search"
            visible: !(page.info.filtersJson || "").startsWith("{") // organize: rule albums are edited in the builder
            onClicked: Navigator.navigate("search", { filtersJson: page.info.filtersJson })
        }
        HeaderButton {
            text: qsTr("Rename Smart Album…")
            iconId: "edit"
            onClicked: renameDialog.open()
        }
        HeaderButton {
            text: qsTr("Delete Smart Album…")
            iconId: "trash"
            onClicked: deleteDialog.open()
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
        emptyTitle: qsTr("No photos match")
        emptyText: qsTr("Photos that match this search show up here as they are added.")
    }

    Dialog {
        id: renameDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: qsTr("Rename Smart Album")
        standardButtons: Dialog.Cancel | Dialog.Ok
        onOpened: { nameField.text = page.info.name || ""; nameField.selectAll(); nameField.forceActiveFocus() }
        TextField {
            id: nameField
            width: 320
            onAccepted: renameDialog.accept()
        }
        onAccepted: smartAlbums.rename(page.smartAlbumId, nameField.text)
    }

    Dialog {
        id: deleteDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: qsTr("Delete “%1”?").arg(page.info.name || "")
        standardButtons: Dialog.Cancel | Dialog.Ok
        Label {
            width: 340
            wrapMode: Text.Wrap
            text: qsTr("Only the saved search is deleted; the photos stay in your library.")
        }
        onAccepted: {
            smartAlbums.remove(page.smartAlbumId)
            Navigator.navigate("albums")
        }
    }
}
