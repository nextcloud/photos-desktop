// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import QtMultimedia
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// A public album opened by its link (SPEC §7.6, Apple SH-6): read-only grid, viewer and export, without an account.
/// A window of its own, so it never mixes with the library of the account shown.
ApplicationWindow {
    id: publicWindow
    // Right-to-left languages: the whole window mirrors (SPEC §9.2); Icon mirrors the arrows that say a direction.
    LayoutMirroring.enabled: Qt.application.layoutDirection === Qt.RightToLeft
    LayoutMirroring.childrenInherit: true

    property alias link: album.link
    property int viewerIndex: -1

    width: 1040
    height: 720
    minimumWidth: 560
    minimumHeight: 400
    title: (album.title || qsTr("Public Album")) + " – " + qsTr("Nextcloud Photos")
    color: csdChrome.radius > 0 ? "transparent" : Theme.contentBackground
    // linux-polish: frameless on GNOME, where the PageHeader is the header bar (client-side decorations).
    flags: Csd.enabled ? (Qt.Window | Qt.FramelessWindowHint) : Qt.Window
    CsdWindowChrome { id: csdChrome }

    PublicAlbumModel {
        id: album
        onExportFinished: (count, folder, error) => {
            if (error.length > 0)
                banner.show(qsTr("Export stopped: %1").arg(error))
            else
                banner.show(qsTr("Exported %n item(s).", "", count), qsTr("Show"), () => App.openFolder(folder))
        }
        onOriginalReady: (index, path) => { if (index === publicWindow.viewerIndex) viewerLayer.videoPath = path }
        onOriginalFailed: (index, message) => banner.show(message)
    }

    Component.onCompleted: album.load()

    header: PageHeader {
        cornerRadius: csdChrome.radius // linux-polish
        title: album.title || qsTr("Public Album")
        subtitle: {
            const parts = [qsTr("Public album on %1").arg(album.host)]
            if (album.state === PublicAlbumModel.Ready)
                parts.push(qsTr("%n item(s)", "", album.count))
            return parts.join(" · ")
        }
        HeaderButton {
            text: qsTr("Export All…")
            iconId: "download"
            primary: true
            enabled: album.state === PublicAlbumModel.Ready && album.count > 0
            onClicked: { exportDialog.indices = []; exportDialog.open() }
        }
        HeaderButton {
            text: qsTr("Copy Link")
            iconId: "copy"
            onClicked: { App.copyText(album.link); banner.show(qsTr("The link was copied.")) }
        }
        HeaderButton {
            text: qsTr("Open in Browser")
            iconId: "open-external"
            onClicked: App.openUrl(album.link)
        }
    }

    GridView {
        id: grid
        anchors.fill: parent
        anchors.margins: 2
        visible: album.state === PublicAlbumModel.Ready
        clip: true
        model: album
        readonly property int columns: Math.max(3, Math.floor(width / 180))
        cellWidth: Math.floor(width / columns)
        cellHeight: cellWidth
        keyNavigationEnabled: true
        focus: true
        ScrollBar.vertical: ScrollBar {}
        header: Label {
            textFormat: Text.PlainText
            width: grid.width
            visible: album.description.length > 0
            height: visible ? implicitHeight : 0
            padding: Theme.margin
            wrapMode: Text.Wrap
            text: album.description
            color: Theme.secondaryText
        }
        delegate: Item {
            id: tile
            required property int index
            required property bool isVideo
            width: grid.cellWidth
            height: grid.cellHeight
            Rectangle {
                anchors.fill: parent
                anchors.margins: 1
                color: Theme.placeholder
                Image {
                    anchors.fill: parent
                    // The bucket that fills the tile in device pixels (SPEC §5.5).
                    readonly property int bucket: grid.cellWidth * Screen.devicePixelRatio > 256 ? 1024 : 256
                    source: album.previewSource(tile.index, bucket)
                    sourceSize: Qt.size(bucket, bucket)
                    fillMode: Image.PreserveAspectCrop
                    asynchronous: true
                    opacity: status === Image.Ready ? 1 : 0
                    Behavior on opacity { NumberAnimation { duration: 150 } }
                }
                Icon {
                    visible: tile.isVideo
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    anchors.margins: 6
                    iconId: "play"
                    color: "white"
                    size: 16
                }
                Rectangle {
                    anchors.fill: parent
                    color: "transparent"
                    border.width: grid.currentIndex === tile.index && grid.activeFocus ? 2 : 0
                    border.color: Theme.accent
                }
            }
            MouseArea {
                anchors.fill: parent
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                onClicked: mouse => {
                    grid.currentIndex = tile.index
                    if (mouse.button === Qt.RightButton)
                        tileMenu.popup()
                    else if (Theme.isKde)
                        publicWindow.openViewer(tile.index)
                }
                onDoubleClicked: publicWindow.openViewer(tile.index)
            }
        }
        Keys.onReturnPressed: openViewer(currentIndex)
        Keys.onSpacePressed: openViewer(currentIndex)
    }

    Menu {
        id: tileMenu
        MenuItem { text: qsTr("Open"); onTriggered: publicWindow.openViewer(grid.currentIndex) }
        MenuItem {
            text: qsTr("Export…")
            onTriggered: { exportDialog.indices = [grid.currentIndex]; exportDialog.open() }
        }
    }

    // Loading and errors (SPEC §6.6).
    BusyIndicator {
        anchors.centerIn: parent
        running: album.state === PublicAlbumModel.Loading || album.state === PublicAlbumModel.Idle
        visible: running
    }
    ColumnLayout {
        anchors.centerIn: parent
        width: Math.min(parent.width - 48, 420)
        visible: album.state === PublicAlbumModel.Failed || (album.state === PublicAlbumModel.Ready && album.count === 0)
        spacing: 10
        Icon {
            Layout.alignment: Qt.AlignHCenter
            iconId: "album"
            size: 56
            color: Theme.tertiaryText
        }
        Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            font: Theme.titleFont
            text: album.state === PublicAlbumModel.Failed ? qsTr("The album could not be opened") : qsTr("This album is empty")
        }
        Label {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            color: Theme.secondaryText
            visible: text.length > 0
            text: album.state === PublicAlbumModel.Failed ? album.error : ""
        }
        Button {
            Layout.alignment: Qt.AlignHCenter
            visible: album.state === PublicAlbumModel.Failed
            text: qsTr("Try Again")
            onClicked: album.load()
        }
    }

    function openViewer(index) {
        if (index < 0 || index >= album.count)
            return
        viewerIndex = index
        viewerLayer.videoPath = ""
        if (album.get(index).isVideo)
            album.fetchOriginal(index)
        viewerLayer.forceActiveFocus()
    }
    function step(delta) {
        const next = viewerIndex + delta
        if (next >= 0 && next < album.count)
            openViewer(next)
    }
    function closeViewer() {
        grid.currentIndex = viewerIndex
        viewerIndex = -1
        grid.forceActiveFocus()
    }

    // The viewer: the 4096 preview (as the web app's public viewer), videos from their downloaded original.
    Rectangle {
        id: viewerLayer
        property string videoPath: ""
        readonly property var current: publicWindow.viewerIndex >= 0 ? album.get(publicWindow.viewerIndex) : ({})
        anchors.fill: parent
        visible: publicWindow.viewerIndex >= 0
        color: "black"
        z: 10
        focus: visible
        Keys.onEscapePressed: publicWindow.closeViewer()
        Keys.onLeftPressed: publicWindow.step(-1)
        Keys.onRightPressed: publicWindow.step(1)
        Keys.onSpacePressed: if (viewerLayer.current.isVideo) player.playbackState === MediaPlayer.PlayingState ? player.pause() : player.play()

        Image {
            id: small
            anchors.fill: parent
            visible: !viewerLayer.current.isVideo || viewerLayer.videoPath.length === 0
            source: publicWindow.viewerIndex >= 0 ? album.previewSource(publicWindow.viewerIndex, 1024) : ""
            fillMode: Image.PreserveAspectFit
            asynchronous: true
        }
        Image {
            anchors.fill: parent
            visible: !viewerLayer.current.isVideo && status === Image.Ready
            source: publicWindow.viewerIndex >= 0 && !viewerLayer.current.isVideo
                    ? album.previewSource(publicWindow.viewerIndex, 4096) : ""
            fillMode: Image.PreserveAspectFit
            asynchronous: true
        }
        VideoOutput {
            id: videoOutput
            anchors.fill: parent
            visible: viewerLayer.current.isVideo === true && viewerLayer.videoPath.length > 0
        }
        MediaPlayer {
            id: player
            videoOutput: videoOutput
            audioOutput: AudioOutput {}
            source: viewerLayer.visible && viewerLayer.current.isVideo && viewerLayer.videoPath.length > 0
                    ? App.fileUrl(viewerLayer.videoPath) : ""
            onSourceChanged: if (source.toString().length > 0) play()
        }
        BusyIndicator {
            anchors.centerIn: parent
            running: viewerLayer.visible && viewerLayer.current.isVideo === true && viewerLayer.videoPath.length === 0
            visible: running
        }
        MouseArea {
            anchors.fill: parent
            onDoubleClicked: publicWindow.closeViewer()
        }
        RowLayout {
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.margins: 12
            ViewerButton {
                iconId: "back"
                text: qsTr("Back to Album")
                onClicked: publicWindow.closeViewer()
            }
            Label {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                color: "white"
                elide: Text.ElideMiddle
                text: viewerLayer.current.name || ""
            }
            ViewerButton {
                iconId: "download"
                text: qsTr("Export…")
                onClicked: { exportDialog.indices = [publicWindow.viewerIndex]; exportDialog.open() }
            }
        }
        ViewerButton {
            anchors.left: parent.left
            anchors.verticalCenter: parent.verticalCenter
            anchors.leftMargin: 12
            visible: publicWindow.viewerIndex > 0
            iconId: "back"
            text: qsTr("Previous")
            onClicked: publicWindow.step(-1)
        }
        ViewerButton {
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            anchors.rightMargin: 12
            visible: publicWindow.viewerIndex >= 0 && publicWindow.viewerIndex < album.count - 1
            iconId: "forward"
            text: qsTr("Next")
            onClicked: publicWindow.step(1)
        }
    }

    FolderDialog {
        id: exportDialog
        property var indices: []
        title: qsTr("Export to Folder")
        onAccepted: {
            album.exportItems(indices, selectedFolder.toString())
            banner.show(qsTr("Exporting %n item(s)…", "", indices.length > 0 ? indices.length : album.count))
        }
    }

    MessageBanner {
        id: banner
        z: 20
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 24
    }

    /// Automation (screenshots): the window's own state.
    function automationState() {
        return JSON.stringify({ state: album.state, title: album.title, count: album.count, error: album.error })
    }
}
