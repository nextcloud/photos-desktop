// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import QtMultimedia
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// The local viewer (SPEC-2026-11-27 §8.5): a file opened from a file manager or the command line, its neighbours in the folder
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
    // win-shell: Live Photo motion, the view turned before a rotated copy is saved, "Show in Library" (SPEC-2026-11-27 §8.5).
    // The buttons over the photo take no Tab focus (as in the Library's viewer); their keys:
    property string a11yKeyboardAlternative: qsTr("Arrow keys, Home, End, Space, Escape, I, L, R, Shift+R, Delete")
    property bool playingLive: false
    property int viewTurns: 0
    property bool findingInLibrary: false
    // When the first picture was on screen (ms since the process started) and whether a sync ran then (SPEC-2026-11-27 §8.5).
    property real firstPictureMs: -1
    property bool syncingAtFirstPicture: false
    readonly property string imageQuery: "&rev=" + localModel.revision
    signal closeRequested()

    function playLive() {
        if (localModel.livePath.length === 0)
            return
        playingLive = true
        livePlayer.position = 0
        livePlayer.play()
    }

    /// Rotate: a JPEG turns in place (after asking, unless "Don't ask again"); other files turn on screen and are
    /// saved as a rotated copy.
    function rotate(clockwise) {
        if (localModel.isVideo || localModel.rotating)
            return
        if (localModel.canRotateInPlace) {
            if (localModel.rotateWithoutAsking)
                localModel.rotate(clockwise)
            else {
                rotateDialog.clockwise = clockwise
                rotateDialog.open()
            }
            return
        }
        viewTurns = (viewTurns + (clockwise ? 1 : 3)) % 4
    }

    function saveRotatedCopy() {
        rotatedCopyDialog.currentFile = localModel.rotatedCopyUrl()
        rotatedCopyDialog.open()
    }

    /// Closes the local viewer and opens the photo in the Library; waits (up to a minute, while the library syncs)
    /// when the index does not have it yet.
    function showInLibrary() {
        const id = localModel.libraryFileId
        if (!id || !App.session)
            return
        if (App.session.item(id).fileId) {
            findingInLibrary = false
            viewer.closeRequested()
            Navigator.openRoute({ kind: "photo", fileId: id })
            return
        }
        findingInLibrary = true
        libraryWait.attempts = 0
        libraryWait.start()
        App.session.syncNow()
    }

    /// The automation hook (`local <command>`): state, live, rotate left|right, rotate-confirm, rotate-cancel,
    /// save-copy <path>, library, close.
    function automation(command) {
        const name = command.split(" ")[0]
        const argument = command.substring(name.length + 1)
        if (name !== "state")
            showChrome()
        switch (name) {
        case "state": return JSON.stringify(automationState())
        case "chrome": showChrome(); return "shown"
        case "live": playLive(); return String(playingLive)
        case "rotate": rotate(argument !== "left"); return rotateDialog.visible ? "asking" : "rotating"
        case "rotate-confirm": rotateDialog.accept(); return "confirmed"
        case "rotate-cancel": rotateDialog.reject(); return "cancelled"
        case "save-copy": localModel.saveRotatedCopy(argument, viewTurns); return "saving"
        case "library": showInLibrary(); return findingInLibrary ? "waiting" : "opened"
        case "close": viewer.closeRequested(); return "closed"
        }
        return "unknown"
    }

    /// What the viewer shows, for the automation hook (`local state`).
    function automationState() {
        const state = localModel.state()
        state.playingLive = playingLive
        state.liveStatus = livePlayer.mediaStatus
        state.livePosition = livePlayer.position
        state.liveDuration = livePlayer.duration
        state.viewTurns = viewTurns
        state.imageStatus = screenImage.status
        state.findingInLibrary = findingInLibrary
        state.firstPictureMs = firstPictureMs
        state.syncingAtFirstPicture = syncingAtFirstPicture
        state.rotateDialog = rotateDialog.visible
        return state
    }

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
            viewer.playingLive = false // win-shell
            viewer.viewTurns = 0
            viewer.findingInLibrary = false
            libraryWait.stop()
        }
        onRotated: (ok, error) => {
            if (!ok)
                Notifier.showMessageIn(viewer, qsTr("The photo could not be rotated: %1").arg(error))
        }
        onCopySaved: (ok, path, error) => {
            if (ok) {
                viewer.viewTurns = 0
                Notifier.showMessageIn(viewer, qsTr("Saved a rotated copy as “%1”.").arg(path.substring(path.lastIndexOf("/") + 1)),
                                   qsTr("Open"), () => localModel.path = path)
            } else {
                Notifier.showMessageIn(viewer, qsTr("The rotated copy could not be saved: %1").arg(error))
            }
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
                    readonly property real fileWidth: viewer.info.width || (screenImage.implicitWidth > 0 ? screenImage.implicitWidth : 1600)
                    readonly property real fileHeight: viewer.info.height || (screenImage.implicitHeight > 0 ? screenImage.implicitHeight : 1200)
                    // win-shell: turned on screen (a rotated copy not saved yet): width and height swap.
                    readonly property bool sideways: viewer.viewTurns % 2 === 1
                    readonly property real naturalWidth: sideways ? fileHeight : fileWidth
                    readonly property real naturalHeight: sideways ? fileWidth : fileHeight
                    // Fit the window, but never larger than one logical pixel per pixel of the photo.
                    readonly property real fitScale: Math.min(stage.width / naturalWidth, stage.height / naturalHeight, 1)
                    width: naturalWidth * fitScale * viewer.zoom
                    height: naturalHeight * fitScale * viewer.zoom
                    x: Math.max(0, (flick.width - width) / 2)
                    y: Math.max(0, (flick.height - height) / 2)

                    Item {
                    id: turner // win-shell: the picture as the file has it, turned by viewTurns
                    anchors.centerIn: parent
                    width: frame.sideways ? parent.height : parent.width
                    height: frame.sideways ? parent.width : parent.height
                    rotation: viewer.viewTurns * 90
                    // At screen size first (fast), the full resolution once zoomed in.
                    Image {
                        id: screenImage
                        anchors.fill: parent
                        source: localModel.isVideo || !localModel.path ? "" : "image://local/" + encodeURIComponent(localModel.path) + "?max=" + viewer.screenPixels + viewer.imageQuery
                        fillMode: Image.PreserveAspectFit
                        asynchronous: true
                        smooth: true
                        mipmap: true
                        visible: fullImage.status !== Image.Ready
                        onStatusChanged: {
                            if (status === Image.Ready && viewer.firstPictureMs < 0) {
                                viewer.firstPictureMs = PerfProbe.uptimeMs()
                                viewer.syncingAtFirstPicture = !!App.session && App.session.syncing
                            }
                        }
                    }
                    Image {
                        id: fullImage
                        anchors.fill: parent
                        readonly property bool wanted: viewer.zoom > 1.05 && (frame.width * Screen.devicePixelRatio > viewer.screenPixels * 0.9)
                        property string loadedFor: ""
                        source: !localModel.isVideo && localModel.path && (wanted || loadedFor === localModel.path)
                                ? "image://local/" + encodeURIComponent(localModel.path) + "?max=0" + viewer.imageQuery : ""
                        onStatusChanged: if (status === Image.Ready) loadedFor = localModel.path
                        fillMode: Image.PreserveAspectFit
                        asynchronous: true
                        smooth: true
                        mipmap: true
                        visible: status === Image.Ready
                    }
                    // win-shell: the motion of a Live Photo, on top of the still (muted, as in the Library's viewer).
                    VideoOutput {
                        id: liveOutput
                        anchors.fill: parent
                        visible: viewer.playingLive && livePlayer.playbackState === MediaPlayer.PlayingState
                        fillMode: VideoOutput.PreserveAspectFit
                    }
                    MediaPlayer {
                        id: livePlayer
                        videoOutput: liveOutput
                        audioOutput: AudioOutput { muted: true }
                        source: localModel.livePath.length > 0 ? App.fileUrl(localModel.livePath) : ""
                        onPlaybackStateChanged: if (playbackState === MediaPlayer.StoppedState) viewer.playingLive = false
                    }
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
                        Label { textFormat: Text.PlainText; color: "white"; text: App.formatDuration(player.position / 1000); font: Theme.smallFont }
                        Slider {
                            Layout.fillWidth: true
                            from: 0
                            to: Math.max(1, player.duration)
                            value: player.position
                            onMoved: player.position = value
                        }
                        Label { textFormat: Text.PlainText; color: "white"; text: App.formatDuration(player.duration / 1000); font: Theme.smallFont }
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
            // win-shell: drag the file out (into a file manager, a mail, another app) when not zoomed in (SPEC §6.4).
            DragHandler {
                target: null
                enabled: viewer.zoom <= 1 && localModel.path.length > 0
                acceptedButtons: Qt.LeftButton
                onActiveChanged: if (active) PhotoDrag.startLocal(stage, [localModel.path])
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
                            textFormat: Text.PlainText
                            Layout.fillWidth: true
                            text: viewer.info.name || ""
                            color: "white"
                            font.weight: Font.DemiBold
                            elide: Text.ElideMiddle
                        }
                        Label {
                            textFormat: Text.PlainText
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

                    // win-shell: Live Photo, rotate, "Show in Library" (SPEC-2026-11-27 §8.5).
                    ViewerButton {
                        visible: localModel.livePath.length > 0 && !localModel.isVideo
                        iconId: "live"
                        text: qsTr("Play Live Photo")
                        checked: viewer.playingLive
                        onClicked: viewer.playLive()
                    }
                    ViewerButton {
                        visible: !localModel.isVideo
                        enabled: !localModel.rotating
                        iconId: "rotate-left"
                        text: qsTr("Rotate Left")
                        onClicked: viewer.rotate(false)
                    }
                    ViewerButton {
                        visible: !localModel.isVideo
                        enabled: !localModel.rotating
                        iconId: "rotate"
                        text: qsTr("Rotate Right")
                        onClicked: viewer.rotate(true)
                    }
                    ViewerButton {
                        visible: localModel.libraryFileId > 0 && !!App.session
                        enabled: !viewer.findingInLibrary
                        iconId: "library"
                        text: viewer.findingInLibrary ? qsTr("Waiting for your library…") : qsTr("Show in Library")
                        onClicked: viewer.showInLibrary()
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
                        ToolTip.visible: hovered || visualFocus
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
            Label { textFormat: Text.PlainText; Layout.fillWidth: true; text: line.title; wrapMode: Text.Wrap }
            Label {
                textFormat: Text.PlainText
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
            textFormat: Text.PlainText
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
                Notifier.showMessageIn(viewer, qsTr("The file could not be moved to the %1.").arg(viewer.trashWord))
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

    // win-shell: a picture turned on screen is saved as a rotated copy (the file itself is not a JPEG that can turn).
    Rectangle {
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 28
        visible: viewer.viewTurns !== 0 && !localModel.isVideo
        width: turnedRow.implicitWidth + 32
        height: turnedRow.implicitHeight + 20
        radius: height / 2
        color: Qt.rgba(0.1, 0.1, 0.1, 0.85)
        RowLayout {
            id: turnedRow
            anchors.centerIn: parent
            spacing: 10
            Label {
                color: "white"
                text: qsTr("Rotated on screen only. This file type cannot be turned in place.")
            }
            Button {
                text: qsTr("Save Rotated Copy…")
                highlighted: enabled
                enabled: !localModel.rotating
                onClicked: viewer.saveRotatedCopy()
            }
            Button {
                text: qsTr("Revert")
                onClicked: viewer.viewTurns = 0
            }
        }
    }

    Dialog {
        id: rotateDialog
        property bool clockwise: true
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: qsTr("Rotate “%1”?").arg(viewer.info.name || "")
        standardButtons: Dialog.Cancel | Dialog.Ok
        ColumnLayout {
            implicitWidth: 400
            width: 400
            spacing: 12
            Label {
                Layout.fillWidth: true
                Layout.maximumWidth: 400
                wrapMode: Text.Wrap
                text: qsTr("The file is changed: only its orientation tag is written, the picture itself stays as it is. Other apps show it turned too.")
            }
            CheckBox {
                id: dontAskRotate
                text: qsTr("Don't ask again")
            }
        }
        Component.onCompleted: {
            const ok = standardButton(Dialog.Ok)
            if (ok)
                ok.text = qsTr("Rotate")
        }
        onOpened: dontAskRotate.checked = false
        onAccepted: {
            if (dontAskRotate.checked)
                localModel.rotateWithoutAsking = true
            localModel.rotate(clockwise)
        }
        onClosed: viewer.forceActiveFocus()
    }

    FileDialog {
        id: rotatedCopyDialog
        title: qsTr("Save Rotated Copy")
        fileMode: FileDialog.SaveFile
        acceptLabel: qsTr("Save")
        nameFilters: [qsTr("JPEG (*.jpg *.jpeg)"), qsTr("PNG (*.png)"), qsTr("All files (*)")]
        onAccepted: localModel.saveRotatedCopy(selectedFile, viewer.viewTurns)
    }

    Timer {
        id: libraryWait
        property int attempts: 0
        interval: 1000
        repeat: true
        onTriggered: {
            ++attempts
            if (App.session && App.session.item(localModel.libraryFileId).fileId) {
                stop()
                viewer.showInLibrary()
            } else if (attempts >= 60) {
                stop()
                viewer.findingInLibrary = false
                Notifier.showMessageIn(viewer, qsTr("This photo is not in your library yet."))
            }
        }
    }

    Timer {
        id: hideTimer
        interval: 2500
        running: true
        onTriggered: {
            if (albumMenu.visible || rotateDialog.visible || localModel.isVideo && player.playbackState !== MediaPlayer.PlayingState)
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
        case Qt.Key_L: // win-shell: L plays a Live Photo's motion
            if (event.modifiers & (Qt.ControlModifier | Qt.MetaModifier | Qt.AltModifier)) return
            viewer.playLive()
            break
        case Qt.Key_R: // win-shell: R turns right, Shift+R left
            if (event.modifiers & (Qt.ControlModifier | Qt.MetaModifier | Qt.AltModifier)) return
            viewer.rotate(!(event.modifiers & Qt.ShiftModifier))
            break
        case Qt.Key_I: if (!(event.modifiers & Qt.ControlModifier)) viewer.infoVisible = !viewer.infoVisible; else return; break
        default: return
        }
        event.accepted = true
        viewer.showChrome()
    }

    Component.onCompleted: forceActiveFocus()
}
