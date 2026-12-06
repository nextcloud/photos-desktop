// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// The photos of one person (Apple PE-3): a grid from the local `personItem` table, loaded from Recognize on opening;
/// rename (or name an unnamed person).
Page {
    id: page

    property string personName
    property bool isNamed: true
    property alias grid: gridView.grid

    background: Rectangle { color: Theme.contentBackground }

    LabelActions {
        id: actions
        session: App.session
        onPersonRenamed: (oldName, newName) => {
            if (oldName === page.personName) {
                page.personName = newName
                page.isNamed = true
            }
        }
    }

    MediaModel {
        id: media
        session: App.session
        source: "person"
        key: page.personName
    }

    header: PageHeader {
        title: page.isNamed ? page.personName : qsTr("Unnamed person")
        subtitle: media.loaded ? qsTr("%n item(s)", "", media.count) : ""
        showBack: StackView.view && StackView.view.depth > 1
        onBackClicked: StackView.view.pop()

        HeaderButton {
            text: page.isNamed ? qsTr("Rename…") : qsTr("Add Name…")
            iconId: "edit"
            primary: !page.isNamed
            onClicked: renameDialog.open()
        }
        // Films: a time-lapse of this person's face (Apple §16.6 FS-1).
        HeaderButton {
            text: qsTr("Through the Years")
            iconId: "film"
            visible: page.isNamed
            onClicked: Navigator.playThroughTheYears(page.personName)
        }
        // create-finish: the person's sticker pack (Apple §15.8.2).
        HeaderButton {
            text: qsTr("Make Sticker Pack…")
            iconId: "sticker"
            visible: page.isNamed
            enabled: media.count > 0
            onClicked: Navigator.openDelightPage("StickerBookPage.qml", { packPerson: page.personName })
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
        emptyTitle: actions.refreshing ? qsTr("Loading…") : qsTr("No photos")
        emptyText: actions.refreshing ? "" : qsTr("The photos of this person are not in your library on this computer yet.")
    }

    Dialog {
        id: renameDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: page.isNamed ? qsTr("Rename Person") : qsTr("Name This Person")
        standardButtons: Dialog.Cancel | Dialog.Ok
        onOpened: {
            nameField.text = page.isNamed ? page.personName : ""
            nameField.selectAll()
            nameField.forceActiveFocus()
        }
        TextField {
            id: nameField
            width: 320
            placeholderText: qsTr("Name")
            Accessible.name: placeholderText
            onAccepted: renameDialog.accept()
        }
        onAccepted: actions.renamePerson(page.personName, nameField.text)
    }

    Component.onCompleted: {
        actions.refreshPerson(personName)
        gridView.grid.forceActiveFocus()
    }
}
