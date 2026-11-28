// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtMultimedia
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// The local viewer (SPEC §8.5): a file opened from a file manager or the command line, its neighbours in the folder
/// (arrow keys), zoom, info from the file, Delete to the trash, and the photo-specific extras: "On your Nextcloud ✓",
/// or Upload / Add to Album…. Works without an account. The first picture is decoded at screen size; the full
/// resolution follows when zoomed in.
FocusScope {
    id: viewer

    readonly property alias model: localModel
    property bool infoVisible: false
    property bool chromeVisible: true
    property real zoom: 1
    readonly property var info: localModel.info
    readonly property string trashWord: Theme.isWindows ? qsTr("Recycle Bin") : qsTr("Trash")
    readonly property int screenPixels: Math.ceil(Math.max(Screen.width, Screen.height) * Screen.devicePixelRatio)
    signal closeRequested()

    focus: true

    function showChrome() {
        chromeVisible = true
        hideTimer.restart()
    }

    LocalViewerModel {
        id: localModel
        session: App.session
        uploads: Uploads
        onPathChanged: {
            viewer.zoom = 1
            flick.contentX = 0
            flick.contentY = 0
            player.stop()
        }
        onEmptied: viewer.closeRequested()
    }

    Rectangle {
        anchors.fill: parent
        color: "black"
    }

    // Swallow clicks and wheel events so nothing behind the viewer reacts.
    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.AllButtons
        onWheel: wheel => wheel.accepted = true
    }

    RowLayout {
        anchors.fill: parent
        spacing: 0

        Item {
            id: stage
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true

            Flickable {
                id: flick
                anchors.fill: parent
                visible: !localModel.isVideo
                contentWidth: Math.max(width, frame.width)
                contentHeight: Math.max(height, frame.height)
                interactive: viewer.zoom > 1
                boundsBehavior: Flickable.StopAtBounds

                Item {
                    id: frame
                    readonly property real naturalWidth: viewer.info.width || (screenImage.implicitWidth > 0 ? screenImage.implicitWidth : 1600)
                    readonly property real naturalHeight: viewer.info.height || (screenImage.implicitHeight > 0 ? screenImage.implicitHeight : 1200)
                    // Fit the window, but never larger than one logical pixel per pixel of the photo.
                    readonly property real fitScale: Math.min(stage.width / naturalWidth, stage.height / naturalHeight, 1)
                    width: naturalWidth * fitScale * viewer.zoom
                    height: naturalHeight * fitScale * viewer.zoom
                    x: Math.max(0, (flick.width - width) / 2)
                    y: Math.max(0, (flick.height - height) / 2)

                    // At screen size first (fast), the full resolution once zoomed in.
                    Image {
                        id: screenImage
                        anchors.fill: parent
                        source: localModel.isVideo || !localModel.path ? "" : "image://local/" + encodeURIComponent(localModel.path) + "?max=" + viewer.screenPixels
                        fillMode: Image.PreserveAspectFit
                        asynchronous: true
                        smooth: true
                        mipmap: true
                        visible: fullImage.status !== Image.Ready
                    }
                    Image {
                        id: fullImage
                        anchors.fill: parent
                        readonly property bool wanted: viewer.zoom > 1.05 && (frame.width * Screen.devicePixelRatio > viewer.screenPixels * 0.9)
                        property string loadedFor: ""
                        source: !localModel.isVideo && localModel.path && (wanted || loadedFor === localModel.path)
                                ? "image://local/" + encodeURIComponent(localModel.path) + "?max=0" : ""
                        onStatusChanged: if (status === Image.Ready) loadedFor = localModel.path
                        fillMode: Image.PreserveAspectFit
                        asynchronous: true
                        smooth: true
                        mipmap: true
                        visible: status === Image.Ready
                    }
                }
            }

            ColumnLayout {
                anchors.centerIn: parent
                visible: !localModel.isVideo && screenImage.status === Image.Error
                spacing: 10
                Icon { Layout.alignment: Qt.AlignHCenter; iconId: "image-missing"; size: 48; color: Qt.rgba(1, 1, 1, 0.6) }
                Label {
                    Layout.alignment: Qt.AlignHCenter
                    color: "white"
                    text: qsTr("This file cannot be shown.")
                }
            }
            BusyIndicator {
                anchors.centerIn: parent
                running: !localModel.isVideo && screenImage.status === Image.Loading
                visible: running
            }

            // Videos play straight from the file.
            Item {
                anchors.fill: parent
                visible: localModel.isVideo
                VideoOutput {
                    id: localVideo
                    anchors.fill: parent
                    fillMode: VideoOutput.PreserveAspectFit
                }
                MediaPlayer {
                    id: player
                    videoOutput: localVideo
                    audioOutput: AudioOutput {}
                    source: localModel.isVideo ? App.fileUrl(localModel.path) : ""
                    onSourceChanged: if (source.toString().length > 0) play()
                }
                TapHandler {
                    onTapped: player.playbackState === MediaPlayer.PlayingState ? player.pause() : player.play()
                }
                Rectangle {
                    anchors.bottom: parent.bottom
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.bottomMargin: 28
                    width: Math.min(parent.width - 48, 640)
                    height: 48
                    radius: 24
                    color: Qt.rgba(0.1, 0.1, 0.1, 0.78)
                    visible: viewer.chromeVisible
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 12
                        anchors.rightMargin: 16
                        spacing: 10
                        ViewerButton {
                            iconId: player.playbackState === MediaPlayer.PlayingState ? "pause" : "play"
                            text: player.playbackState === MediaPlayer.PlayingState ? qsTr("Pause") : qsTr("Play")
                            onClicked: player.playbackState === MediaPlayer.PlayingState ? player.pause() : player.play()
                        }
                        Label { color: "white"; text: App.formatDuration(player.position / 1000); font: Theme.smallFont }
                        Slider {
                            Layout.fillWidth: true
                            from: 0
                            to: Math.max(1, player.duration)
                            value: player.position
                            onMoved: player.position = value
                        }
                        Label { color: "white"; text: App.formatDuration(player.duration / 1000); font: Theme.smallFont }
                    }
                }
            }

            WheelHandler {
                target: null
                acceptedModifiers: Qt.ControlModifier
                onWheel: event => viewer.zoom = Math.max(1, Math.min(16, viewer.zoom * (event.angleDelta.y > 0 ? 1.15 : 1 / 1.15)))
            }
            WheelHandler {
                target: null
                acceptedModifiers: Qt.NoModifier
                enabled: viewer.zoom <= 1
                property real accumulated: 0
                onWheel: event => {
                    accumulated += event.angleDelta.y + event.angleDelta.x
                    if (accumulated <= -120) { accumulated = 0; localModel.next() }
                    else if (accumulated >= 120) { accumulated = 0; localModel.previous() }
                }
            }
            PinchHandler {
                target: null
                property real base: 1
                onActiveChanged: base = viewer.zoom
                onActiveScaleChanged: viewer.zoom = Math.max(1, Math.min(16, base * activeScale))
            }
            TapHandler {
                acceptedButtons: Qt.LeftButton
                enabled: !localModel.isVideo
                onDoubleTapped: viewer.zoom = viewer.zoom > 1 ? 1 : 2.5
                onTapped: viewer.chromeVisible ? hideTimer.triggered() : viewer.showChrome()
            }
            HoverHandler {
                onPointChanged: viewer.showChrome()
            }

            ViewerButton {
                anchors.left: parent.left
                anchors.leftMargin: 16
                anchors.verticalCenter: parent.verticalCenter
                iconId: "back"
                text: qsTr("Previous")
                large: true
                visible: viewer.chromeVisible && localModel.index > 0
                onClicked: localModel.previous()
            }
            ViewerButton {
                anchors.right: parent.right
                anchors.rightMargin: 16
                anchors.verticalCenter: parent.verticalCenter
                iconId: "forward"
                text: qsTr("Next")
                large: true
                visible: viewer.chromeVisible && localModel.index >= 0 && localModel.index < localModel.count - 1
                onClicked: localModel.next()
            }

            // Top bar: back, file name and position, the Nextcloud state, info, delete.
            Rectangle {
                id: topBar
                anchors.left: parent.left
                anchors.right: parent.right
                height: 64
                opacity: viewer.chromeVisible ? 1 : 0
                visible: opacity > 0
                Behavior on opacity { NumberAnimation { duration: 200 } }
                gradient: Gradient {
                    GradientStop { position: 0; color: Qt.rgba(0, 0, 0, 0.6) }
                    GradientStop { position: 1; color: "transparent" }
                }
                // linux-polish: in a frameless GNOME window the top bar is the header bar (moves, maximises).
                CsdDragArea { anchors.fill: parent }
                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 12
                    anchors.rightMargin: 12
                    spacing: 6
                    CsdWindowControls {
                        visible: Csd.enabled && buttons.length > 0 && !!Window.window && (Window.window.flags & Qt.FramelessWindowHint) !== 0
                        buttons: Csd.startButtons
                        color: "white"
                    }
                    ViewerButton {
                        iconId: App.session ? "back" : "close"
                        text: App.session ? qsTr("Back to Library") : qsTr("Close")
                        onClicked: viewer.closeRequested()
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 0
                        Label {
                            Layout.fillWidth: true
                            text: viewer.info.name || ""
                            color: "white"
                            font.weight: Font.DemiBold
                            elide: Text.ElideMiddle
                        }
                        Label {
                            Layout.fillWidth: true
                            text: [viewer.info.date ? App.formatDate(viewer.info.date, true) : "",
                                   localModel.count > 1 ? qsTr("%1 of %2").arg(localModel.index + 1).arg(localModel.count) : ""]
                                  .filter(s => s.length > 0).join(" · ")
                            color: Qt.rgba(1, 1, 1, 0.75)
                            font: Theme.smallFont
                            elide: Text.ElideRight
                        }
                    }

                    // The Nextcloud state of this file.
                    RowLayout {
                        spacing: 6
                        Layout.rightMargin: 6
                        BusyIndicator {
                            visible: localModel.presence === LocalViewerModel.Checking || localModel.presence === LocalViewerModel.Uploading
                            running: visible
                            implicitWidth: 22
                            implicitHeight: 22
                        }
                        Label {
                            visible: localModel.presence === LocalViewerModel.Checking || localModel.presence === LocalViewerModel.Uploading
                            text: localModel.presence === LocalViewerModel.Uploading ? qsTr("Uploading…") : qsTr("Checking your Nextcloud…")
                            color: Qt.rgba(1, 1, 1, 0.8)
                            font: Theme.smallFont
                        }
                        Rectangle {
                            id: onServerBadge
                            visible: localModel.presence === LocalViewerModel.OnServer
                            implicitWidth: badgeRow.implicitWidth + 20
                            implicitHeight: 30
                            radius: 15
                            color: Qt.rgba(1, 1, 1, 0.14)
                            RowLayout {
                                id: badgeRow
                                anchors.centerIn: parent
                                spacing: 6
                                Icon { iconId: "check"; size: 14; color: "#57e389" }
                                Label { text: qsTr("On your Nextcloud"); color: "white"; font: Theme.smallFont }
                            }
                            ToolTip.visible: badgeHover.hovered
                            ToolTip.delay: 600
                            ToolTip.text: qsTr("A file with this name and size is in your Photos.")
                            HoverHandler { id: badgeHover }
                        }
                        Button {
                            visible: localModel.presence === LocalViewerModel.NotOnServer || localModel.presence === LocalViewerModel.CheckFailed
                            text: qsTr("Upload")
                            icon.name: Theme.iconName("upload")
                            icon.source: Theme.iconSource("upload")
                            highlighted: true
                            onClicked: Uploads.upload([localModel.path], "")
                        }
                        Button {
                            id: addToAlbumButton
                            visible: (localModel.presence === LocalViewerModel.NotOnServer || localModel.presence === LocalViewerModel.CheckFailed)
                                     && !!App.session && !!App.session.features.photosDAV
                            text: qsTr("Add to Album…")
                            onClicked: albumMenu.popup(addToAlbumButton, 0, addToAlbumButton.height)
                            Menu {
                                id: albumMenu
                                MenuItem {
                                    text: qsTr("New Album…")
                                    onTriggered: newAlbumDialog.open()
                                }
                                MenuSeparator {}
                                Repeater {
                                    model: albumMenu.opened && App.session ? App.session.recentAlbums(10) : []
                                    delegate: MenuItem {
                                        required property var modelData
                                        text: modelData.title
                                        onTriggered: Uploads.upload([localModel.path], modelData.id)
                                    }
                                }
                            }
                        }
                    }

                    ViewerButton {
                        iconId: "info"
                        text: qsTr("Info")
                        checked: viewer.infoVisible
                        onClicked: viewer.infoVisible = !viewer.infoVisible
                    }
                    ViewerButton {
                        iconId: "folder"
                        text: Theme.isWindows ? qsTr("Show in Explorer") : qsTr("Show in Folder")
                        onClicked: App.openFolder(viewer.info.folder || "")
                    }
                    ViewerButton {
                        iconId: "trash"
                        text: qsTr("Move to %1…").arg(viewer.trashWord)
                        onClicked: trashDialog.open()
                    }
                    CsdWindowControls { // linux-polish
                        visible: Csd.enabled && buttons.length > 0 && !!Window.window && (Window.window.flags & Qt.FramelessWindowHint) !== 0
                        buttons: Csd.endButtons
                        color: "white"
                    }
                }
            }
        }

        // Info from the file itself.
        Pane {
            Layout.fillHeight: true
            Layout.preferredWidth: 300
            visible: viewer.infoVisible
            padding: Theme.margin
            background: Rectangle {
                color: Theme.palette.window
                Rectangle { width: 1; height: parent.height; color: Theme.separator }
            }
            ColumnLayout {
                anchors.fill: parent
                spacing: 12
                RowLayout {
                    Layout.fillWidth: true
                    Label { Layout.fillWidth: true; text: qsTr("Info"); font: Theme.titleFont }
                    ToolButton {
                        icon.name: Theme.iconName("close")
                        icon.source: Theme.iconSource("close")
                        display: AbstractButton.IconOnly
                        text: qsTr("Close")
                        onClicked: viewer.infoVisible = false
                        ToolTip.visible: hovered
                        ToolTip.text: text
                    }
                }
                InfoLine {
                    iconId: "memories"
                    title: viewer.info.date ? App.formatDate(viewer.info.date, true) : ""
                    subtitle: viewer.info.dateFromExif ? "" : qsTr("Date of the file (no capture date)")
                }
                InfoLine {
                    iconId: localModel.isVideo ? "video" : "photo"
                    title: viewer.info.name || ""
                    subtitle: [viewer.info.width ? qsTr("%1 × %2").arg(viewer.info.width).arg(viewer.info.height) : "",
                               viewer.info.width ? qsTr("%1 MP").arg((viewer.info.width * viewer.info.height / 1e6).toFixed(1)) : "",
                               viewer.info.size !== undefined ? App.formatBytes(viewer.info.size) : ""]
                              .filter(s => s.length > 0).join(" · ")
                }
                InfoLine {
                    iconId: "photo"
                    visible: !!viewer.info.camera
                    title: viewer.info.camera || ""
                    subtitle: [viewer.info.lens || "", viewer.info.exposure || ""].filter(s => s.length > 0).join("\n")
                }
                InfoLine {
                    iconId: "folder"
                    title: viewer.info.folder || ""
                }
                InfoLine {
                    iconId: localModel.presence === LocalViewerModel.OnServer ? "check" : "upload"
                    visible: localModel.presence !== LocalViewerModel.NoAccount && localModel.presence !== LocalViewerModel.Unknown
                    title: localModel.presence === LocalViewerModel.OnServer ? qsTr("On your Nextcloud")
                           : localModel.presence === LocalViewerModel.Checking ? qsTr("Checking your Nextcloud…")
                           : localModel.presence === LocalViewerModel.Uploading ? qsTr("Uploading…")
                           : localModel.presence === LocalViewerModel.CheckFailed ? qsTr("Your Nextcloud could not be checked")
                           : qsTr("Not on your Nextcloud yet")
                }
                Item { Layout.fillHeight: true }
            }
        }
    }

    component InfoLine: RowLayout {
        id: line
        property string iconId
        property string title
        property string subtitle
        Layout.fillWidth: true
        spacing: 12
        visible: title.length > 0
        Icon {
            Layout.alignment: Qt.AlignTop
            iconId: line.iconId
            size: 18
            color: Theme.secondaryText
        }
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 2
            Label { Layout.fillWidth: true; text: line.title; wrapMode: Text.Wrap }
            Label {
                Layout.fillWidth: true
                visible: text.length > 0
                text: line.subtitle
                color: Theme.secondaryText
                font: Theme.smallFont
                wrapMode: Text.Wrap
            }
        }
    }

    Dialog {
        id: trashDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: qsTr("Move “%1” to the %2?").arg(viewer.info.name || "").arg(viewer.trashWord)
        standardButtons: Dialog.Cancel | Dialog.Ok
        Label {
            width: 360
            wrapMode: Text.Wrap
            text: localModel.presence === LocalViewerModel.OnServer
                  ? qsTr("The copy on your Nextcloud stays.")
                  : qsTr("This file is not on your Nextcloud. You can restore it from the %1.").arg(viewer.trashWord)
        }
        Component.onCompleted: {
            const ok = standardButton(Dialog.Ok)
            if (ok)
                ok.text = qsTr("Move to %1").arg(viewer.trashWord)
        }
        onAccepted: {
            if (!localModel.trash())
                window.showMessage(qsTr("The file could not be moved to the %1.").arg(viewer.trashWord))
        }
        onClosed: viewer.forceActiveFocus()
    }

    Dialog {
        id: newAlbumDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: qsTr("New Album")
        standardButtons: Dialog.Cancel | Dialog.Ok
        onOpened: { albumName.text = ""; albumName.forceActiveFocus() }
        TextField {
            id: albumName
            width: 320
            placeholderText: qsTr("Album name")
            onAccepted: newAlbumDialog.accept()
        }
        onAccepted: {
            const name = albumName.text.trim()
            if (name.length === 0)
                return
            Uploads.upload([localModel.path], App.session.createAlbum(name))
        }
        onClosed: viewer.forceActiveFocus()
    }

    Timer {
        id: hideTimer
        interval: 2500
        running: true
        onTriggered: {
            if (albumMenu.visible || localModel.isVideo && player.playbackState !== MediaPlayer.PlayingState)
                return
            viewer.chromeVisible = false
        }
    }

    Keys.onPressed: event => {
        switch (event.key) {
        case Qt.Key_Left: localModel.previous(); break
        case Qt.Key_Right: localModel.next(); break
        case Qt.Key_Home: localModel.first(); break
        case Qt.Key_End: localModel.last(); break
        case Qt.Key_Escape:
            if (viewer.zoom > 1) viewer.zoom = 1
            else viewer.closeRequested()
            break
        case Qt.Key_Space:
            if (localModel.isVideo) { player.playbackState === MediaPlayer.PlayingState ? player.pause() : player.play() }
            else localModel.next()
            break
        case Qt.Key_Plus:
        case Qt.Key_Equal: viewer.zoom = Math.min(16, viewer.zoom * 1.25); break
        case Qt.Key_Minus: viewer.zoom = Math.max(1, viewer.zoom / 1.25); break
        case Qt.Key_0: viewer.zoom = 1; break
        case Qt.Key_1: viewer.zoom = Math.max(1, 1 / (frame.fitScale * Screen.devicePixelRatio)); break
        case Qt.Key_Delete:
        case Qt.Key_Backspace: trashDialog.open(); break
        case Qt.Key_I: if (!(event.modifiers & Qt.ControlModifier)) viewer.infoVisible = !viewer.infoVisible; else return; break
        default: return
        }
        event.accepted = true
        viewer.showChrome()
    }

    Component.onCompleted: forceActiveFocus()
}
