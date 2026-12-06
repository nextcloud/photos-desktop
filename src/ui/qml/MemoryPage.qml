// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// One memory's photos (Apple §7.12) with "Save as Album" (ME-4).
Page {
    id: page

    property string memoryId
    property string memoryTitle
    property string memorySubtitle
    property string fileIds
    property string albumName
    property string memoryKind // Films: trips fly between their stops
    property alias grid: gridView.grid

    background: Rectangle { color: Theme.contentBackground }

    // A memory opened by its id alone (a link from outside): its title and photos come from the memories.
    Loader {
        active: page.memoryId.length > 0 && page.fileIds.length === 0
        sourceComponent: MemoryModel {
            session: App.session
            function fill() {
                const found = memory(page.memoryId)
                if (!found.fileIds)
                    return
                page.memoryTitle = found.title || ""
                page.memorySubtitle = found.subtitle || ""
                page.memoryKind = found.kind || ""
                page.albumName = albumName(page.memoryId)
                page.fileIds = found.fileIds
            }
            onCountChanged: fill()
            Component.onCompleted: fill()
        }
    }

    MediaModel {
        id: media
        session: App.session
        source: "ids"
        key: page.fileIds
    }

    header: PageHeader {
        title: page.memoryTitle
        subtitle: [page.memorySubtitle, media.loaded ? qsTr("%n item(s)", "", media.count) : ""].filter(s => s.length > 0).join(" · ")
        showBack: StackView.view && StackView.view.depth > 1
        onBackClicked: StackView.view.pop()
        // Films: the memory as a film (Apple §15.1 MF-1).
        HeaderButton {
            text: qsTr("Play Film")
            iconId: "film"
            primary: true
            enabled: media.count > 0
            onClicked: Navigator.playFilm({ memoryId: page.memoryId, title: page.memoryTitle, subtitle: page.memorySubtitle,
                                         kind: page.memoryKind, fileIds: page.fileIds })
        }
        // create-finish: a card of the memory (Apple §15.8.3): its best photos with its title and dates.
        HeaderButton {
            text: qsTr("Create Card…")
            iconId: "collage"
            enabled: media.count > 0
            onClicked: page.createCard()
        }
        HeaderButton {
            text: qsTr("Save as Album…")
            iconId: "album"
            visible: !!App.session && !!App.session.features.photosDAV
            onClicked: saveDialog.open()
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
        emptyTitle: qsTr("Nothing here yet")
    }

    Component.onCompleted: gridView.grid.forceActiveFocus()

    // create-finish: "Create Card…", also for the automation hook ("page card").
    function createCard() {
        return Navigator.openDelightPage("CollagePage.qml", { fileIds: page.fileIds.split(",").map(s => Number(s)),
                                                          cardTitle: page.memoryTitle, cardSubtitle: page.memorySubtitle })
    }
    function automation(argument) {
        return argument === "card" ? (createCard() ? "opened" : "failed") : "unknown"
    }

    Dialog {
        id: saveDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: qsTr("Save as Album")
        standardButtons: Dialog.Cancel | Dialog.Ok
        onOpened: { nameField.text = page.albumName || page.memoryTitle; nameField.selectAll(); nameField.forceActiveFocus() }
        ColumnLayout {
            width: 360
            spacing: Theme.spacingM
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("A new album with the %n item(s) of this memory. Only your own photos can be added.", "", media.count)
            }
            TextField {
                id: nameField
                Layout.fillWidth: true
                onAccepted: saveDialog.accept()
            }
        }
        onAccepted: {
            const name = nameField.text.trim().replace(/\//g, "-")
            if (name.length === 0)
                return
            const id = App.session.createAlbum(name)
            const ids = page.fileIds.split(",").map(s => Number(s))
            App.session.addToAlbum(id, ids)
            Notifier.showMessage(qsTr("Saved “%1” as an album.").arg(name))
        }
    }
}
