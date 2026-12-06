// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtCore
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtMultimedia
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// The viewer (Apple §7.2, §17.1): the photo as a stage on black, progressive loading (cached tile → 1024 → 4096 →
/// original), zoom and pan, videos and Live Photos, controls that step aside while you look, an info panel.
FocusScope {
    id: viewer
    // d8-quality: the viewer's controls have keys (arrows, Space, Escape, F, I, E, T, Delete); the audit takes this as their
    // keyboard way (they also take Tab focus where the platform gives it to buttons).
    property string a11yKeyboardAlternative: qsTr("Arrow keys, Space, Escape, F, I, E, T, Delete")

    property var model
    property int startIndex: 0
    property int currentIndex: startIndex
    property bool infoVisible: false
    signal closeRequested()
    signal infoToggled()

    readonly property var current: model && currentIndex >= 0 && currentIndex < model.count ? model.get(currentIndex) : ({})
    readonly property var currentFileId: current.fileId || 0
    // viewer: read again when the index changed (a date or place adjusted from the info panel shows at once).
    readonly property var details: (facts.mediaRevision, currentFileId && App.session ? App.session.item(currentFileId) : ({}))
    readonly property bool isVideo: !!current.isVideo
    readonly property string title: details.timestamp ? App.formatDate(details.timestamp, true) : ""
    // Editing (D5): an edited photo shows its rendition (from the previews; the original file is not edited).
    readonly property int editsRevision: App.session && App.session.edits ? App.session.edits.revision : 0
    readonly property bool edited: editsRevision >= 0 && !!currentFileId && !!App.session && !!App.session.edits
                                   && App.session.edits.hasEdit(currentFileId)

    property bool chromeVisible: true
    // viewer: the filmstrip along the bottom (T or its button; remembered), shown and hidden with the other controls.
    readonly property bool filmstripShown: viewerSettings.filmstrip && !!model && model.count > 1
    // linux-polish: the window buttons of a frameless GNOME window sit in the window's top-right corner: over the photo,
    // or in the info panel's header when it is open (never next to the panel's own close button).
    readonly property bool csdFrameless: Csd.enabled && !!Window.window && (Window.window.flags & Qt.FramelessWindowHint) !== 0
    property real zoom: 1
    property string originalPath: ""
    property real originalProgress: 0
    property bool playingLive: false
    property string livePath: ""

    focus: true

    function next() { if (model && currentIndex < model.count - 1) currentIndex++ }
    function previous() { if (currentIndex > 0) currentIndex-- }
    function toggleFavorite() { if (currentFileId) App.session.toggleFavorite(currentFileId) }
    function afterDelete() {
        // The model drops the item; stay at the same position (the next photo) or close when none is left.
        deleteTimer.restart()
    }
    /// For the automation hook: how the video is played.
    function videoState() {
        return JSON.stringify({ status: video.status, message: video.message, mediaStatus: player.mediaStatus,
                                playing: player.playbackState === MediaPlayer.PlayingState, position: player.position,
                                duration: player.duration, streamed: video.bytesStreamed(), error: player.errorString })
    }
    // testdata: plays the motion of a Live Photo (the Live button; automation "live-play").
    function playLive() {
        if (!details.isLivePhoto)
            return false
        playingLive = true
        if (livePath.length === 0) {
            const cached = App.session.cachedOriginal(details.livePhotoPeer)
            if (cached.length > 0)
                livePath = cached
            else
                App.session.requestOriginal(details.livePhotoPeer)
        } else {
            livePlayer.play()
        }
        return true
    }
    /// media-finish: for the automation hook: how an edited photo is drawn.
    function gpuState() {
        return JSON.stringify({ edited: viewer.edited, available: gpuEdit.available, engaged: gpuEdit.engaged,
                                ready: gpuEdit.ready, bucket: gpuEdit.shownBucket, large: large.status === Image.Ready })
    }
    function liveState() {
        return JSON.stringify({ isLivePhoto: !!details.isLivePhoto, peer: details.livePhotoPeer || 0, playing: playingLive,
                                path: livePath, mediaStatus: livePlayer.mediaStatus, position: livePlayer.position,
                                duration: livePlayer.duration, error: livePlayer.errorString })
    }
    function showChrome() {
        chromeVisible = true
        hideTimer.restart()
    }
    function toggleFilmstrip() {
        viewerSettings.filmstrip = !viewerSettings.filmstrip
        showChrome()
    }
    /// viewer: an album, place, person or tag from the info panel: its page, with the viewer closed.
    function openCollection(target, args) {
        Navigator.navigate(target, args) // people and tags open from their overview pages (Back returns there)
        Navigator.closeViewer()
    }

    Settings {
        id: viewerSettings
        category: "viewer"
        property bool filmstrip: true
    }
    PhotoFacts {
        id: facts
        session: App.session
        // Read only while the panel shows them (the exposure line may ask the server).
        fileId: viewer.infoVisible ? viewer.currentFileId : 0
    }

    onCurrentFileIdChanged: {
        zoom = 1
        flick.contentX = 0
        flick.contentY = 0
        originalPath = ""
        originalProgress = 0
        playingLive = false
        livePath = ""
        if (currentFileId) {
            App.session.noteViewed(currentFileId)
            // share-offline: a kept offline file or the desktop client's copy first (SPEC §7.19, §5.6). Videos play
            // through the VideoController (core-finish), which asks the same local copies first.
            if (!isVideo) {
                const local = App.session.localCopy(currentFileId) || App.session.offline.displayFile(currentFileId)
                if (local.length > 0)
                    originalPath = local
            }
        }
    }

    Timer {
        id: deleteTimer
        interval: 250
        onTriggered: {
            if (!viewer.model || viewer.model.count === 0)
                viewer.closeRequested()
            else if (viewer.currentIndex >= viewer.model.count)
                viewer.currentIndex = viewer.model.count - 1
        }
    }

    Connections {
        target: App.session
        function onOriginalReady(fileId, path) {
            if (fileId === viewer.currentFileId)
                viewer.originalPath = path
            else if (fileId === viewer.details.livePhotoPeer)
                viewer.livePath = path
        }
        function onOriginalProgress(fileId, fraction) {
            if (fileId === viewer.currentFileId)
                viewer.originalProgress = fraction
        }
        function onOriginalFailed(fileId, message) {
            if (fileId === viewer.currentFileId)
                Notifier.showMessage(message)
        }
    }

    // delight-a: the photo's deep colour behind it (Apple §16.8; black with Settings › Look or increased contrast).
    Rectangle {
        anchors.fill: parent
        color: AmbientLook.backdrop(viewer.details.blurhash || "")
        Behavior on color { ColorAnimation { duration: 400 } }
    }

    RowLayout {
        anchors.fill: parent
        spacing: 0

        Item {
            id: stage
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true

            // The photo: zoomable and pannable.
            Flickable {
                id: flick
                anchors.fill: parent
                visible: !viewer.isVideo
                contentWidth: Math.max(width, photoFrame.width)
                contentHeight: Math.max(height, photoFrame.height)
                interactive: viewer.zoom > 1
                boundsBehavior: Flickable.StopAtBounds

                Item {
                    id: photoFrame
                    readonly property size editedSize: viewer.edited
                        ? App.session.edits.editedSize(viewer.currentFileId, viewer.details.width || 1600, viewer.details.height || 1200)
                        : Qt.size(viewer.details.width || 1600, viewer.details.height || 1200)
                    readonly property real naturalWidth: editedSize.width
                    readonly property real naturalHeight: editedSize.height
                    readonly property real fitScale: Math.min(stage.width / naturalWidth, stage.height / naturalHeight)
                    width: naturalWidth * fitScale * viewer.zoom
                    height: naturalHeight * fitScale * viewer.zoom
                    x: Math.max(0, (flick.width - width) / 2)
                    y: Math.max(0, (flick.height - height) / 2)

                    // 1. Whatever the grid already had (instant), 2. 1024, 3. 4096 when large or zoomed, 4. the original.
                    Image {
                        id: tile
                        anchors.fill: parent
                        source: viewer.currentFileId ? (viewer.editsRevision, viewer.model.previewSource(viewer.currentIndex, 256)) : ""
                        fillMode: Image.PreserveAspectFit
                        asynchronous: true
                        smooth: true
                        visible: medium.status !== Image.Ready
                    }
                    Image {
                        id: medium
                        anchors.fill: parent
                        source: viewer.currentFileId ? (viewer.editsRevision, viewer.model.previewSource(viewer.currentIndex, 1024)) : ""
                        fillMode: Image.PreserveAspectFit
                        asynchronous: true
                        smooth: true
                        mipmap: true
                        visible: large.status !== Image.Ready
                    }
                    Image {
                        id: large
                        anchors.fill: parent
                        readonly property bool wanted: photoFrame.width * Screen.devicePixelRatio > 1100 || viewer.zoom > 1.2
                        // media-finish: no large CPU rendition while the GPU draws the edited photo.
                        source: viewer.currentFileId && wanted && !gpuEdit.engaged ? (viewer.editsRevision, viewer.model.previewSource(viewer.currentIndex, 4096)) : ""
                        fillMode: Image.PreserveAspectFit
                        asynchronous: true
                        smooth: true
                        mipmap: true
                        visible: status === Image.Ready && original.status !== Image.Ready
                    }
                    Image {
                        id: original
                        anchors.fill: parent
                        source: viewer.originalPath.length > 0 && !viewer.isVideo && !viewer.edited
                                ? "image://local/" + encodeURIComponent(viewer.originalPath) : ""
                        fillMode: Image.PreserveAspectFit
                        asynchronous: true
                        smooth: true
                        mipmap: true
                        visible: status === Image.Ready
                    }
                    // media-finish: an edited photo drawn by the GPU renderer (same shader as the editor); the CPU
                    // renditions above stay underneath until it is ready, and are used when the GPU can't be.
                    EditViewerGpu {
                        id: gpuEdit
                        anchors.fill: parent
                        session: App.session
                        fileId: viewer.edited && !viewer.isVideo ? viewer.currentFileId : 0
                        revision: viewer.editsRevision
                        bucket: large.wanted ? 4096 : 1024
                        visible: ready
                    }
                    // Live Photo motion, on top of the still.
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
                        source: viewer.playingLive && viewer.livePath.length > 0 ? App.fileUrl(viewer.livePath) : ""
                        // edit2: Loop and Bounce repeat the motion (Bounce plays forwards again: Qt plays no video backwards).
                        loops: (App.session.edits.revision, ["loop", "bounce"].includes(App.session.edits.liveEffect(viewer.currentFileId)))
                               ? MediaPlayer.Infinite : 1
                        onSourceChanged: if (source.toString().length > 0) play()
                        onPlaybackStateChanged: if (playbackState === MediaPlayer.StoppedState) viewer.playingLive = false
                    }
                }

                // Load the original when zoomed past what the 4096 preview holds.
                onContentWidthChanged: {
                    if (viewer.zoom > 2 && viewer.originalPath.length === 0 && viewer.currentFileId)
                        App.session.requestOriginal(viewer.currentFileId)
                }
            }

            // A video: streamed in byte ranges, from a cached original, or as the server's rendition (VideoController).
            Item {
                anchors.fill: parent
                visible: viewer.isVideo
                VideoOutput {
                    id: videoOutput
                    anchors.fill: parent
                    fillMode: VideoOutput.PreserveAspectFit
                }
                MediaPlayer {
                    id: player
                    videoOutput: videoOutput
                    audioOutput: AudioOutput {}
                }
                VideoController {
                    id: video
                    session: App.session
                    player: player
                    fileId: viewer.isVideo ? viewer.currentFileId : 0
                }
                Image {
                    anchors.fill: parent
                    visible: player.playbackState !== MediaPlayer.PlayingState && player.position === 0
                    source: viewer.currentFileId && viewer.isVideo ? viewer.model.previewSource(viewer.currentIndex, 1024) : ""
                    fillMode: Image.PreserveAspectFit
                    asynchronous: true
                }
                ColumnLayout {
                    anchors.centerIn: parent
                    readonly property bool waiting: video.status === "loading" || video.status === "preparing"
                        || (video.status === "streaming" && (player.mediaStatus === MediaPlayer.LoadingMedia
                                                             || player.mediaStatus === MediaPlayer.StalledMedia
                                                             || player.mediaStatus === MediaPlayer.BufferingMedia))
                    readonly property bool problem: video.status === "unsupported" || video.status === "failed"
                    visible: viewer.isVideo && (waiting || problem)
                    width: Math.min(parent.width - 48, 420)
                    spacing: 10
                    BusyIndicator { Layout.alignment: Qt.AlignHCenter; running: parent.visible && parent.waiting; visible: running }
                    Label {
                        textFormat: Text.PlainText
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.Wrap
                        color: "white"
                        text: video.status === "loading"
                              ? (video.progress > 0 ? qsTr("Loading video… %1 %").arg(Math.round(video.progress * 100)) : qsTr("Loading video…"))
                              : video.message.length > 0 ? video.message : qsTr("Loading video…")
                    }
                    RowLayout {
                        Layout.alignment: Qt.AlignHCenter
                        visible: parent.problem
                        spacing: 8
                        Button { text: qsTr("Try Again"); visible: video.status === "failed"; onClicked: video.retry() }
                        Button { text: qsTr("Download…"); onClicked: Commands.all.exportSelection.trigger() }
                        Button { text: qsTr("Open in Browser"); onClicked: App.session.openInBrowser(viewer.currentFileId) }
                    }
                }
                MouseArea {
                    anchors.fill: parent
                    onClicked: player.playbackState === MediaPlayer.PlayingState ? player.pause() : player.play()
                }
                // Transport controls
                Rectangle {
                    anchors.bottom: parent.bottom
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.bottomMargin: 28 + (filmstrip.visible ? filmstrip.height : 0)
                    width: Math.min(parent.width - 48, 640)
                    height: 48
                    radius: 24
                    color: Qt.rgba(0.1, 0.1, 0.1, 0.78)
                    visible: viewer.isVideo && video.ready && viewer.chromeVisible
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

            // Wheel: Ctrl zooms, otherwise next/previous when not zoomed (photo viewers on every platform).
            WheelHandler {
                target: null
                acceptedModifiers: Qt.ControlModifier
                onWheel: event => viewer.zoom = Math.max(1, Math.min(8, viewer.zoom * (event.angleDelta.y > 0 ? 1.15 : 1 / 1.15)))
            }
            WheelHandler {
                target: null
                acceptedModifiers: Qt.NoModifier
                enabled: viewer.zoom <= 1
                property real accumulated: 0
                onWheel: event => {
                    accumulated += event.angleDelta.y + event.angleDelta.x
                    if (accumulated <= -120) { accumulated = 0; viewer.next() }
                    else if (accumulated >= 120) { accumulated = 0; viewer.previous() }
                }
            }
            PinchHandler {
                target: null
                property real base: 1
                onActiveChanged: base = viewer.zoom
                onActiveScaleChanged: viewer.zoom = Math.max(1, Math.min(8, base * activeScale))
            }
            TapHandler {
                acceptedButtons: Qt.LeftButton
                enabled: !viewer.isVideo
                onDoubleTapped: viewer.zoom = viewer.zoom > 1 ? 1 : 2.5
                onTapped: viewer.chromeVisible ? hideTimer.triggered() : viewer.showChrome()
            }
            TapHandler { // the mouse's Back button, as on the pages
                acceptedButtons: Qt.BackButton
                onTapped: viewer.closeRequested()
            }
            HoverHandler {
                id: hover
                onPointChanged: viewer.showChrome()
            }
            // win-shell: drag the photo out as a file (a file manager, a mail, another app) when not zoomed in (SPEC §6.4).
            DragHandler {
                target: null
                enabled: viewer.zoom <= 1 && !viewer.isVideo && !!viewer.currentFileId
                acceptedButtons: Qt.LeftButton
                onActiveChanged: if (active && App.session) PhotoDrag.start(stage, App.session, [viewer.currentFileId])
            }

            // Previous / next arrows at the sides.
            ViewerButton {
                anchors.left: parent.left
                anchors.leftMargin: 16
                anchors.verticalCenter: parent.verticalCenter
                iconId: "back"
                text: qsTr("Previous")
                large: true
                visible: viewer.chromeVisible && viewer.currentIndex > 0
                onClicked: viewer.previous()
            }
            ViewerButton {
                anchors.right: parent.right
                anchors.rightMargin: 16
                anchors.verticalCenter: parent.verticalCenter
                iconId: "forward"
                text: qsTr("Next")
                large: true
                visible: viewer.chromeVisible && viewer.model && viewer.currentIndex < viewer.model.count - 1
                onClicked: viewer.next()
            }

            // Top bar
            Rectangle {
                id: topBar
                anchors.left: parent.left
                anchors.right: parent.right
                height: 64
                opacity: viewer.chromeVisible ? 1 : 0
                visible: opacity > 0
                Behavior on opacity { NumberAnimation { duration: 200 } }
                gradient: Gradient {
                    GradientStop { position: 0; color: Qt.rgba(0, 0, 0, 0.55) }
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
                        visible: viewer.csdFrameless && buttons.length > 0
                        buttons: Csd.startButtons
                        color: "white"
                    }
                    Rectangle { // linux-polish: window buttons apart from the viewer's own
                        visible: viewer.csdFrameless && Csd.startButtons.length > 0
                        Layout.preferredWidth: 1
                        Layout.preferredHeight: 22
                        Layout.leftMargin: 4
                        Layout.rightMargin: 4
                        color: Qt.rgba(1, 1, 1, 0.3)
                    }
                    ViewerButton {
                        iconId: "back"
                        text: qsTr("Back to Library")
                        onClicked: viewer.closeRequested()
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 0
                        Label {
                            textFormat: Text.PlainText
                            Layout.fillWidth: true
                            text: viewer.title
                            color: "white"
                            font.weight: Font.DemiBold
                            elide: Text.ElideRight
                        }
                        Label {
                            textFormat: Text.PlainText
                            Layout.fillWidth: true
                            text: [viewer.details.place || "", viewer.model ? qsTr("%1 of %2").arg(viewer.currentIndex + 1).arg(viewer.model.count) : ""]
                                  .filter(s => s.length > 0).join(" · ")
                            color: Qt.rgba(1, 1, 1, 0.75)
                            font: Theme.smallFont
                            elide: Text.ElideRight
                        }
                    }
                    ViewerButton {
                        visible: !!viewer.details.isLivePhoto
                        iconId: "live"
                        text: qsTr("Play Live Photo")
                        checked: viewer.playingLive
                        onClicked: viewer.playLive()
                    }
                    ViewerButton {
                        // Editing (D5)
                        visible: !viewer.isVideo
                        iconId: "edit"
                        text: qsTr("Edit")
                        onClicked: Navigator.openEditor(viewer.currentFileId)
                    }
                    ViewerButton {
                        iconId: viewer.current.isFavorite ? "favorite-filled" : "favorite"
                        text: viewer.current.isFavorite ? qsTr("Remove from Favorites") : qsTr("Add to Favorites")
                        onClicked: viewer.toggleFavorite()
                    }
                    ViewerButton {
                        iconId: "info"
                        text: viewer.infoVisible ? qsTr("Hide Info (I)") : qsTr("Show Info (I)")
                        checked: viewer.infoVisible
                        onClicked: viewer.infoToggled()
                    }
                    ViewerButton {
                        visible: !!viewer.model && viewer.model.count > 1
                        iconId: "grid"
                        text: viewerSettings.filmstrip ? qsTr("Hide Filmstrip (T)") : qsTr("Show Filmstrip (T)")
                        checked: viewerSettings.filmstrip
                        onClicked: viewer.toggleFilmstrip()
                    }
                    ViewerButton {
                        iconId: "download"
                        text: qsTr("Export…")
                        onClicked: Commands.all.exportSelection.trigger()
                    }
                    ViewerButton {
                        iconId: "trash"
                        text: qsTr("Delete…")
                        visible: viewer.details.canDelete !== false
                        onClicked: Navigator.confirmDelete([viewer.currentFileId])
                    }
                    ViewerButton {
                        id: moreButton
                        iconId: "more"
                        text: qsTr("More")
                        onClicked: moreMenu.popup(moreButton, moreButton.width - moreMenu.width, moreButton.height)
                        Menu {
                            id: moreMenu
                            MenuItem {
                                text: qsTr("Show Original")
                                enabled: !viewer.isVideo && viewer.originalPath.length === 0
                                onTriggered: App.session.requestOriginal(viewer.currentFileId)
                            }
                            // photographer: ratings, flags, similar photos, external editors (Apple §15.2, §15.5)
                            CullRatingMenu { targets: () => [viewer.currentFileId] }
                            CullFlagMenu { targets: () => [viewer.currentFileId] }
                            MenuItem { action: Commands.all.showSimilar }
                            CullEditMenu { target: () => viewer.isVideo ? 0 : viewer.currentFileId; enabled: !viewer.isVideo }
                            MenuSeparator {}
                            // core-finish: date and location
                            MenuItem { text: qsTr("Adjust Date & Time…"); enabled: !!viewer.details.isOwn; onTriggered: Navigator.adjustDate([viewer.currentFileId]) }
                            MenuItem { text: qsTr("Adjust Location…"); enabled: !!viewer.details.isOwn; onTriggered: Navigator.adjustLocation([viewer.currentFileId]) }
                            // delight-b: postcard, sticker, then and now (Apple §16.7.1, §15.8.2, §15.6)
                            MenuSeparator {}
                            MenuItem { action: Commands.all.sendPostcard }
                            MenuItem { action: Commands.all.makeSticker }
                            MenuItem {
                                text: qsTr("Then and Now")
                                enabled: !viewer.isVideo
                                onTriggered: Navigator.openDelightPage("ThenNowPage.qml", { aroundFileId: viewer.currentFileId })
                            }
                            MenuSeparator {}
                            MenuItem { text: qsTr("Open in Browser"); onTriggered: App.session.openInBrowser(viewer.currentFileId) }
                            MenuItem { text: qsTr("Copy Link"); onTriggered: App.copyText(App.session.webUrl(viewer.currentFileId)) }
                            MenuSeparator {}
                            MenuItem {
                                text: viewer.details.isArchived ? qsTr("Unarchive") : qsTr("Archive")
                                enabled: !!viewer.details.isOwn
                                onTriggered: {
                                    App.session.archiveItems([viewer.currentFileId], !viewer.details.isArchived)
                                    viewer.afterDelete()
                                }
                            }
                            MenuItem { action: Commands.all.fullScreen }
                        }
                    }
                    // linux-polish: the window's buttons, set apart; in the info panel's header while it is open.
                    Rectangle {
                        visible: endControls.visible
                        Layout.preferredWidth: 1
                        Layout.preferredHeight: 22
                        Layout.leftMargin: 4
                        Layout.rightMargin: 4
                        color: Qt.rgba(1, 1, 1, 0.3)
                    }
                    CsdWindowControls {
                        id: endControls
                        visible: viewer.csdFrameless && buttons.length > 0 && !viewer.infoVisible
                        buttons: Csd.endButtons
                        color: "white"
                    }
                }
            }

            // viewer: the filmstrip (shared with the culling view), over the photo with the other controls.
            Filmstrip {
                id: filmstrip
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: 84
                visible: viewer.filmstripShown && opacity > 0
                opacity: viewer.chromeVisible ? 1 : 0
                Behavior on opacity { NumberAnimation { duration: 200 } }
                color: Qt.rgba(0, 0, 0, 0.55)
                model: viewer.model
                current: viewer.currentIndex
                onActivated: index => {
                    viewer.currentIndex = index
                    viewer.showChrome()
                }
            }

            // photographer: the photo's rating and flag in a corner (Apple §15.2).
            CullMarkBadge {
                anchors.left: parent.left
                anchors.bottom: parent.bottom
                anchors.margins: 16
                anchors.bottomMargin: 16 + (filmstrip.visible ? filmstrip.height : 0)
                Behavior on anchors.bottomMargin { NumberAnimation { duration: 200 } }
                mark: AppWindow.cull ? (AppWindow.cull.actions.revision, viewer.currentFileId ? AppWindow.cull.actions.mark(viewer.currentFileId) : ({})) : ({})
                size: 15
            }

            // Loading the original
            ProgressBar {
                anchors.bottom: parent.bottom
                anchors.left: parent.left
                anchors.right: parent.right
                visible: !viewer.isVideo && viewer.originalProgress > 0 && viewer.originalProgress < 1
                value: viewer.originalProgress
            }
        }

        InfoPanel {
            Layout.fillHeight: true
            Layout.preferredWidth: 320
            visible: viewer.infoVisible
            details: viewer.details
            facts: facts
            windowControls: viewer.csdFrameless && Csd.endButtons.length > 0
            onCloseRequested: viewer.infoToggled()
            onNavigateRequested: (target, args) => viewer.openCollection(target, args)
            onAdjustDateRequested: Navigator.adjustDate([viewer.currentFileId])
            onAdjustLocationRequested: Navigator.adjustLocation([viewer.currentFileId])
        }
    }

    Timer {
        id: hideTimer
        interval: 2500
        running: true
        onTriggered: if (!moreMenu.visible && !filmstrip.hovered) viewer.chromeVisible = viewer.isVideo ? player.playbackState !== MediaPlayer.PlayingState : false
    }

    Keys.onPressed: event => {
        // photographer: P X U 0–5 rate the photo shown, then the next one with auto-advance (Apple §15.2).
        if (AppWindow.cull && AppWindow.cull.viewerKey(event, viewer)) {
            event.accepted = true
            return
        }
        // Any key brings the controls back (they hide after a moment), also one that does nothing else here.
        if (event.key !== Qt.Key_Shift && event.key !== Qt.Key_Control && event.key !== Qt.Key_Alt && event.key !== Qt.Key_Meta)
            viewer.showChrome()
        switch (event.key) {
        case Qt.Key_Left: viewer.previous(); break
        case Qt.Key_Right: viewer.next(); break
        case Qt.Key_Home: viewer.currentIndex = 0; break
        case Qt.Key_End: if (viewer.model) viewer.currentIndex = viewer.model.count - 1; break
        case Qt.Key_Back: viewer.closeRequested(); break // the keyboard's or the mouse driver's Back key
        case Qt.Key_Escape:
            if (viewer.zoom > 1) viewer.zoom = 1
            else viewer.closeRequested()
            break
        case Qt.Key_Space:
            if (viewer.isVideo) { player.playbackState === MediaPlayer.PlayingState ? player.pause() : player.play() }
            else viewer.closeRequested()
            break
        case Qt.Key_Plus:
        case Qt.Key_Equal: viewer.zoom = Math.min(8, viewer.zoom * 1.25); break
        case Qt.Key_Minus: viewer.zoom = Math.max(1, viewer.zoom / 1.25); break
        case Qt.Key_0: viewer.zoom = 1; break
        case Qt.Key_Delete:
        case Qt.Key_Backspace: Navigator.confirmDelete([viewer.currentFileId]); break
        case Qt.Key_I: if (!(event.modifiers & Qt.ControlModifier)) viewer.infoToggled(); else return; break
        case Qt.Key_T: if (!(event.modifiers & (Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier))) viewer.toggleFilmstrip(); else return; break
        case Qt.Key_Return:
        case Qt.Key_Enter: if (!viewer.isVideo) Navigator.openEditor(viewer.currentFileId); break // Editing (D5)
        default: return
        }
        event.accepted = true
        viewer.showChrome()
    }

    Component.onCompleted: forceActiveFocus()
}
