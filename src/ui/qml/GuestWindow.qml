// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// Guest Mode (Apple §16.8 adapted from Apple §16.8.3): a full-screen window with only the chosen albums — a grid, a
/// viewer with the photo's colour behind it and a slideshow. Nothing can be shared, deleted, edited or favourited; the
/// window cannot be closed; "End Guest Mode" asks for the owner (system authentication or the app PIN).
Window {
    id: guest
    // Right-to-left languages: the whole window mirrors (SPEC §9.2); Icon mirrors the arrows that say a direction.
    LayoutMirroring.enabled: Application.layoutDirection === Qt.RightToLeft
    LayoutMirroring.childrenInherit: true

    property int albumIndex: 0
    property int viewerIndex: -1
    property bool slideshow: false
    readonly property string albumId: GuestMode.albumIds.length > albumIndex ? GuestMode.albumIds[albumIndex] : ""
    readonly property var current: viewerIndex >= 0 && viewerIndex < media.count ? media.get(viewerIndex) : ({})

    title: qsTr("Guest Mode")
    color: Theme.contentBackground
    flags: Qt.Window | Qt.FramelessWindowHint
    width: 1280
    height: 800

    // Only "End Guest Mode" ends it.
    onClosing: close => close.accepted = false

    /// The automation hook's view.
    function automationState() {
        return JSON.stringify({ albums: GuestMode.albumIds, album: albumId, count: media.count, viewer: viewerIndex,
                                protectedExit: GuestMode.protectedExit, ending: GuestMode.ending, message: GuestMode.message })
    }
    function openViewer(index) { viewerIndex = index }
    function closeViewer() {
        slideshow = false
        viewerIndex = -1
        grid.forceActiveFocus()
    }

    MediaModel {
        id: media
        session: App.session
        source: "album"
        key: guest.albumId
    }
    Component.onCompleted: if (App.session) App.session.refreshAlbum(albumId, false)
    onAlbumIdChanged: if (App.session && albumId.length > 0) App.session.refreshAlbum(albumId, false)

    Connections {
        target: GuestMode
        function onPinRequired() { pinDialog.open() }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        ToolBar {
            Layout.fillWidth: true
            implicitHeight: Theme.headerHeight
            background: Rectangle {
                color: Theme.contentBackground
                Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.separator }
            }
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: Theme.margin
                anchors.rightMargin: Theme.margin
                spacing: 12
                Label {
                    text: qsTr("Guest Mode")
                    font: Theme.titleFont
                }
                TabBar {
                    visible: GuestMode.albumTitles.length > 1
                    currentIndex: guest.albumIndex
                    onCurrentIndexChanged: guest.albumIndex = currentIndex
                    Repeater {
                        model: GuestMode.albumTitles
                        TabButton {
                            required property string modelData
                            text: modelData
                            width: implicitWidth
                        }
                    }
                }
                Label {
                    textFormat: Text.PlainText
                    visible: GuestMode.albumTitles.length === 1
                    text: GuestMode.albumTitles.length === 1 ? GuestMode.albumTitles[0] : ""
                    color: Theme.secondaryText
                }
                Item { Layout.fillWidth: true }
                Label {
                    textFormat: Text.PlainText
                    visible: GuestMode.message.length > 0
                    text: GuestMode.message
                    color: Theme.isWindows ? "#c42b1c" : "#e01b24"
                }
                IconButton {
                    text: qsTr("Slideshow")
                    iconId: "slideshow"
                    enabled: media.count > 0
                    onClicked: {
                        guest.viewerIndex = Math.max(0, guest.viewerIndex)
                        guest.slideshow = true
                    }
                }
                IconButton {
                    text: qsTr("End Guest Mode")
                    iconId: "lock"
                    highlighted: enabled
                    enabled: !GuestMode.ending
                    onClicked: GuestMode.requestEnd()
                }
            }
        }

        GridView {
            id: grid
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: Theme.gridSpacing
            clip: true
            model: media
            focus: guest.viewerIndex < 0
            keyNavigationEnabled: true
            readonly property int columns: Math.max(3, Math.floor(width / 200))
            cellWidth: Math.floor(width / columns)
            cellHeight: cellWidth
            ScrollBar.vertical: ScrollBar {}
            delegate: Item {
                id: tile
                required property int index
                required property bool isVideo
                width: grid.cellWidth
                height: grid.cellHeight
                Rectangle {
                    anchors.fill: parent
                    anchors.margins: Theme.gridSpacing / 2
                    color: Theme.placeholder
                    Image {
                        anchors.fill: parent
                        source: media.previewSource(tile.index, 256)
                        sourceSize: Qt.size(256, 256)
                        fillMode: Image.PreserveAspectCrop
                        asynchronous: true
                    }
                    Icon {
                        visible: tile.isVideo
                        anchors.right: parent.right
                        anchors.bottom: parent.bottom
                        anchors.margins: 6
                        iconId: "video"
                        size: 18
                        color: "white"
                    }
                    border.width: grid.currentIndex === tile.index && grid.activeFocus ? 2 : 0
                    border.color: Theme.accent
                }
                TapHandler { onTapped: guest.openViewer(tile.index) }
            }
            Keys.onReturnPressed: guest.openViewer(currentIndex)
        }
    }

    // The viewer: the photo on its own colour (Apple §16.8), ←/→ to page, Esc back to the grid; on the stage every
    // viewer shares (zoom, pan, controls that step aside). Nothing here exports, shares, edits or drags a photo out.
    Rectangle {
        id: viewer
        anchors.fill: parent
        visible: guest.viewerIndex >= 0
        color: AmbientLook.backdrop(AmbientLook.blurhash(guest.current.fileId || 0))
        Behavior on color { ColorAnimation { duration: 400 } } // no Motion token this long
        focus: visible
        // Every key ends here: nothing behind the viewer reacts.
        Keys.onPressed: event => {
            if (!stage.handleKey(event)) {
                if (event.key === Qt.Key_Escape) guest.closeViewer()
                else if (event.key === Qt.Key_Space) guest.slideshow = !guest.slideshow
            }
            event.accepted = true
        }

        ViewerStage {
            id: stage
            anchors.fill: parent
            automationName: "guest"

            itemKey: guest.viewerIndex
            source: guest.viewerIndex >= 0 ? media.previewSource(guest.viewerIndex, 1024) : ""
            detailSource: guest.viewerIndex >= 0 ? media.previewSource(guest.viewerIndex, 4096) : ""

            canGoPrevious: guest.viewerIndex > 0
            canGoNext: guest.viewerIndex >= 0 && guest.viewerIndex < media.count - 1
            onPrevious: guest.viewerIndex = Math.max(0, guest.viewerIndex - 1)
            onNext: guest.viewerIndex = Math.min(media.count - 1, guest.viewerIndex + 1)
            onBackRequested: guest.closeViewer()

            // A click at the sides pages (a guest may not know the keys); zoomed in, the photo is dragged there.
            MouseArea {
                anchors.left: parent.left
                anchors.bottom: parent.bottom
                width: parent.width / 5
                height: parent.height - 80
                enabled: stage.zoom <= stage.minimumZoom
                onClicked: stage.goPrevious()
            }
            MouseArea {
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                width: parent.width / 5
                height: parent.height - 80
                enabled: stage.zoom <= stage.minimumZoom
                onClicked: stage.goNext()
            }

            topBar: [
                StageButton {
                    iconId: "back"
                    text: qsTr("Back to the Album")
                    onClicked: guest.closeViewer()
                },
                Item { Layout.fillWidth: true },
                StageButton {
                    iconId: guest.slideshow ? "pause" : "play"
                    text: guest.slideshow ? qsTr("Pause Slideshow") : qsTr("Play Slideshow")
                    onClicked: guest.slideshow = !guest.slideshow
                }
            ]
        }
        Timer {
            interval: 5000
            repeat: true
            running: guest.slideshow && viewer.visible
            onTriggered: guest.viewerIndex = (guest.viewerIndex + 1) % Math.max(1, media.count)
        }
    }

    Dialog {
        id: pinDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: qsTr("End Guest Mode")
        standardButtons: Dialog.Cancel | Dialog.Ok
        onOpened: { pinField.text = ""; pinField.forceActiveFocus() }
        onAccepted: GuestMode.endWithPin(pinField.text)
        ColumnLayout {
            spacing: 8
            Label { text: qsTr("Enter your app PIN.") }
            TextField {
                id: pinField
                Layout.preferredWidth: 260
                echoMode: TextInput.Password
                onAccepted: pinDialog.accept()
            }
        }
    }

    // With app lock on, the lock still covers the app as usual.
    LockScreen {}
}
