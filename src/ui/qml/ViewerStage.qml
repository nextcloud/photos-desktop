// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtMultimedia
import Nextcloud.Photos
import Nextcloud.Photos.Core
import "ViewerStages.js" as Stages

/// The photo stage every viewer shares (the Library's viewer, the local viewer, a public album's and Guest Mode's):
/// one photo or video, fitted; zoom (Ctrl+wheel, pinch, double click, + − 0 1) and pan; paging by wheel, keys and the
/// arrows at the sides; the motion of a Live Photo over the still; a video with its transport bar; and the controls
/// over the photo, which step aside after a moment and come back with any key or pointer move.
///
/// A viewer gives the pictures (`previewSource` → `source` → `detailSource` → `fullSource`, each shown once it is
/// loaded), says what it shows (`itemKey`, `isVideo`, `naturalSize`), answers `previous()` and `next()`, and puts its
/// own buttons into `topBar` and anything else over the photo as children. The keys stay with the viewer, which owns
/// the focus: it passes the ones it does not use itself to `handleKey()`.
Item {
    id: stage

    // MARK: What is shown

    /// What identifies the item shown (a file id, a path, an index): when it changes, the stage fits the new item.
    property var itemKey
    property bool isVideo: false
    /// The photo's size in pixels, as shown (after its edits); empty: the size of the picture loaded as `source`.
    property size naturalSize: Qt.size(0, 0)
    /// Whether a photo smaller than the stage is enlarged to fill it. Off: at most one logical pixel per pixel.
    property bool upscale: true
    /// The picture turned on screen, in quarter turns clockwise.
    property int quarterTurns: 0

    /// The pictures of the photo, from fast to full: each is shown as soon as it is loaded, over the ones before.
    property url previewSource
    property url source
    property url detailSource
    property url fullSource
    readonly property alias previewStatus: previewImage.status
    readonly property alias sourceStatus: sourceImage.status
    readonly property alias detailStatus: detailImage.status
    readonly property alias fullStatus: fullImage.status
    /// Which picture is on screen: "preview", "source", "detail", "full", "video" or "" (nothing loaded yet).
    readonly property string visibleLayer: isVideo ? "video"
                                           : fullImage.visible ? "full" : detailImage.visible ? "detail"
                                           : sourceImage.status === Image.Ready ? "source"
                                           : previewImage.status === Image.Ready ? "preview" : ""
    /// Drawn over the pictures in the photo's frame (zooms, pans and turns with it).
    property alias photoOverlay: photoLayer.data

    /// The motion of a Live Photo (playLive() plays it over the still, muted).
    property url liveSource
    property int liveLoops: 1
    readonly property alias playingLive: d.playingLive
    readonly property alias livePlayer: liveMedia

    /// A video: its player (a viewer that streams sets the player's source itself), or a file to play at once.
    readonly property alias player: videoMedia
    property url videoSource
    /// Shown until the video plays.
    property url posterSource
    /// Whether the video can be played (the transport bar shows).
    property bool videoReady: true
    readonly property bool videoPlaying: videoMedia.playbackState === MediaPlayer.PlayingState
    /// No sound from the video (automation: `stage mute`).
    property bool muted: false

    // MARK: Paging and dragging

    property bool canGoPrevious: false
    property bool canGoNext: false
    /// The arrows at the sides, ←/→, the wheel.
    signal previous()
    signal next()
    /// The mouse's Back button.
    signal backRequested()
    /// The photo is dragged out of the window (only when it is not zoomed in, where dragging pans).
    property bool dragEnabled: false
    signal dragStarted()

    // MARK: Zoom

    /// 1 is "fits the stage". The limit is the same in every viewer: 16 × the fitted size. At 8 (the Library's
    /// former limit) a 50-megapixel photo in a small window did not reach its own pixels (the "100 %" of the 1 key);
    /// 16 is what the local viewer had, and reaches 100 % for anything up to about 150 megapixels in a full window.
    readonly property real minimumZoom: 1
    property real maximumZoom: 16
    readonly property alias zoom: d.zoom
    /// The scale at which the photo fits, and the zoom at which one pixel of the photo is one pixel of the screen.
    readonly property alias fitScale: frame.fitScale
    readonly property real actualSizeZoom: Math.max(minimumZoom, Math.min(maximumZoom, 1 / (frame.fitScale * Screen.devicePixelRatio)))
    /// The photo's size on the stage, in logical pixels.
    readonly property alias photoWidth: frame.width
    readonly property alias photoHeight: frame.height
    readonly property real wheelStep: 1.15
    readonly property real keyStep: 1.25
    readonly property real doubleClickZoom: 2.5

    // MARK: The controls over the photo

    /// Whether the controls show. They hide `chromeTimeout` after the last key or pointer move — not while a video is
    /// paused, one of them has the keyboard focus or the viewer holds them (a menu is open, …).
    property bool chromeVisible: true
    property bool holdChrome: false
    property int chromeTimeout: 2500
    readonly property bool chromeFocused: {
        const window = stage.Window.window
        return !!window && isInside(stage.Window.activeFocusItem)
    }
    /// Room at the bottom taken by the viewer's own controls (a filmstrip): the transport bar sits above it.
    property real bottomInset: 0
    /// The window's own buttons in the top bar (a frameless GNOME window, where the top bar is the header bar).
    property bool windowControls: false
    property bool endWindowControls: true
    readonly property bool csdFrameless: windowControls && Csd.enabled && !!Window.window
                                         && (Window.window.flags & Qt.FramelessWindowHint) !== 0
    /// The viewer's buttons and titles in the top bar (a row).
    property alias topBar: topRow.data
    /// Anything else over the photo; it does not hide with the controls unless it binds to `chromeVisible`.
    default property alias overlay: overlayLayer.data
    /// The name this stage answers to in automation (`stage <name> state`).
    property string automationName: ""

    clip: true

    QtObject {
        id: d
        property real zoom: 1
        property bool playingLive: false
    }

    function isInside(item) {
        for (let i = item; i; i = i.parent) {
            if (i === stage)
                return true
        }
        return false
    }

    // MARK: Zoom and pan

    /// Zooms to `factor` (clamped), keeping the point of the photo under `focus` (in the stage; the centre without
    /// one) where it is.
    function zoomTo(factor, focus) {
        const target = Math.max(minimumZoom, Math.min(maximumZoom, factor))
        if (target === d.zoom)
            return
        const fx = focus ? focus.x : flick.width / 2
        const fy = focus ? focus.y : flick.height / 2
        const px = frame.width > 0 ? (flick.contentX + fx - frame.x) / frame.width : 0.5
        const py = frame.height > 0 ? (flick.contentY + fy - frame.y) / frame.height : 0.5
        d.zoom = target
        flick.contentX = Math.max(0, Math.min(flick.contentWidth - flick.width, px * frame.width + frame.x - fx))
        flick.contentY = Math.max(0, Math.min(flick.contentHeight - flick.height, py * frame.height + frame.y - fy))
    }
    function zoomIn(focus) { zoomTo(d.zoom * keyStep, focus) }
    function zoomOut(focus) { zoomTo(d.zoom / keyStep, focus) }
    function zoomToFit() { zoomTo(minimumZoom) }
    /// 100 %: one pixel of the photo on one pixel of the screen (never smaller than fitted).
    function zoomToActualSize(focus) { zoomTo(actualSizeZoom, focus) }
    /// A double click: in, or back to fitted.
    function toggleZoom(focus) { zoomTo(d.zoom > minimumZoom ? minimumZoom : doubleClickZoom, focus) }
    /// Fitted and unpanned, without motion (a new item).
    function resetView() {
        d.zoom = 1
        flick.contentX = 0
        flick.contentY = 0
    }

    /// Whether a button, slider or other control over the photo is at the point (in the stage).
    function controlAt(point) {
        let item = stage
        let p = point
        while (item) {
            const child = item.childAt(p.x, p.y)
            if (!child)
                return false
            if (child instanceof Control)
                return true
            p = item.mapToItem(child, p)
            item = child
        }
        return false
    }

    function goPrevious() { if (canGoPrevious) previous() }
    function goNext() { if (canGoNext) next() }

    onItemKeyChanged: {
        resetView()
        d.playingLive = false
        liveMedia.stop()
    }

    // MARK: Live Photo and video

    /// Plays the motion once `liveSource` is there (a viewer may fetch it after asking).
    function playLive() {
        d.playingLive = true
        if (liveSource.toString().length > 0) {
            liveMedia.position = 0
            liveMedia.play()
        }
    }
    onLiveSourceChanged: {
        liveMedia.source = liveSource
        if (d.playingLive && liveSource.toString().length > 0)
            liveMedia.play()
    }
    function togglePlayback() {
        if (videoPlaying)
            videoMedia.pause()
        else
            videoMedia.play()
    }
    onVideoSourceChanged: {
        videoMedia.source = videoSource
        if (videoSource.toString().length > 0)
            videoMedia.play()
    }

    // MARK: Controls

    function showChrome() {
        chromeVisible = true
        hideTimer.restart()
    }
    /// Hides the controls, unless something keeps them (then it tries again after the timeout).
    function hideChrome() {
        if (holdChrome || chromeFocused || (isVideo && !videoPlaying)) {
            hideTimer.restart()
            return
        }
        chromeVisible = false
    }
    onChromeFocusedChanged: if (chromeFocused) showChrome()

    Timer {
        id: hideTimer
        interval: stage.chromeTimeout
        running: true
        onTriggered: stage.hideChrome()
    }

    /// The keys every viewer shares; true when the key was one of them (and is accepted). Any key but a modifier
    /// brings the controls back. Escape only un-zooms and Space only plays a video here: what they do otherwise
    /// (close, next, slideshow) is the viewer's.
    function handleKey(event) {
        if (event.key !== Qt.Key_Shift && event.key !== Qt.Key_Control && event.key !== Qt.Key_Alt && event.key !== Qt.Key_Meta)
            showChrome()
        switch (event.key) {
        case Qt.Key_Left: goPrevious(); break
        case Qt.Key_Right: goNext(); break
        case Qt.Key_Escape:
            if (d.zoom <= minimumZoom)
                return false
            zoomToFit()
            break
        case Qt.Key_Space:
            if (!isVideo)
                return false
            togglePlayback()
            break
        case Qt.Key_Plus:
        case Qt.Key_Equal: zoomIn(); break
        case Qt.Key_Minus: zoomOut(); break
        case Qt.Key_0: zoomToFit(); break
        case Qt.Key_1: zoomToActualSize(); break
        default: return false
        }
        event.accepted = true
        return true
    }

    // MARK: Automation

    /// What the stage shows (`stage state`).
    function automationState() {
        const round = value => Math.round(value * 100) / 100
        return {
            name: automationName, item: String(itemKey), isVideo: isVideo, layer: visibleLayer,
            zoom: round(d.zoom), maximumZoom: maximumZoom, actualSizeZoom: round(actualSizeZoom), fitScale: round(frame.fitScale * 100) / 1,
            stage: [Math.round(width), Math.round(height)],
            photo: [Math.round(frame.x - flick.contentX), Math.round(frame.y - flick.contentY), Math.round(frame.width), Math.round(frame.height)],
            turns: quarterTurns, canGoPrevious: canGoPrevious, canGoNext: canGoNext,
            chromeVisible: chromeVisible, chromeFocused: chromeFocused, playingLive: d.playingLive,
            videoPlaying: videoPlaying, muted: muted,
            status: [previewImage.status, sourceImage.status, detailImage.status, fullImage.status]
        }
    }
    function automation(command) {
        const parts = command.split(" ")
        switch (parts[0]) {
        case "state": break
        case "zoom-in": zoomIn(); break
        case "zoom-out": zoomOut(); break
        case "fit": zoomToFit(); break
        case "actual": zoomToActualSize(); break
        case "zoom": zoomTo(parseFloat(parts[1]) || 1); break
        case "next": goNext(); break
        case "previous": goPrevious(); break
        case "chrome":
            if (parts[1] === "hide") hideChrome()
            else if (parts[1] === "show") showChrome()
            break
        case "live": playLive(); break
        default: return "unknown stage command"
        }
        return JSON.stringify(automationState())
    }
    Component.onCompleted: {
        if (AutomationRegistry.enabled)
            Stages.add(stage) // the `stage` command (Automation.qml) finds it there
    }
    Component.onDestruction: Stages.remove(stage)

    // MARK: The photo

    Flickable {
        id: flick
        anchors.fill: parent
        visible: !stage.isVideo
        contentWidth: Math.max(width, frame.width)
        contentHeight: Math.max(height, frame.height)
        interactive: stage.zoom > stage.minimumZoom
        boundsBehavior: Flickable.StopAtBounds

        Item {
            id: frame
            // Without a size from the viewer: the loaded picture's own (its sourceSize: unlike the implicit size it
            // does not depend on the item's size, which depends on this), 4:3 until then.
            readonly property real fileWidth: stage.naturalSize.width > 0 ? stage.naturalSize.width
                                              : sourceImage.sourceSize.width > 0 ? sourceImage.sourceSize.width : 1600
            readonly property real fileHeight: stage.naturalSize.height > 0 ? stage.naturalSize.height
                                               : sourceImage.sourceSize.height > 0 ? sourceImage.sourceSize.height : 1200
            readonly property bool sideways: stage.quarterTurns % 2 !== 0
            readonly property real naturalWidth: sideways ? fileHeight : fileWidth
            readonly property real naturalHeight: sideways ? fileWidth : fileHeight
            readonly property real fitScale: {
                const fit = Math.min(stage.width / naturalWidth, stage.height / naturalHeight)
                return stage.upscale ? fit : Math.min(fit, 1)
            }
            width: naturalWidth * fitScale * stage.zoom
            height: naturalHeight * fitScale * stage.zoom
            x: Math.max(0, (flick.width - width) / 2)
            y: Math.max(0, (flick.height - height) / 2)

            Item {
                id: turner // the picture as the file has it, turned by quarterTurns
                anchors.centerIn: parent
                width: frame.sideways ? parent.height : parent.width
                height: frame.sideways ? parent.width : parent.height
                rotation: stage.quarterTurns * 90

                Image {
                    id: previewImage
                    anchors.fill: parent
                    source: stage.previewSource
                    fillMode: Image.PreserveAspectFit
                    asynchronous: true
                    visible: sourceImage.status !== Image.Ready && !detailImage.visible && !fullImage.visible
                }
                Image {
                    id: sourceImage
                    anchors.fill: parent
                    source: stage.source
                    fillMode: Image.PreserveAspectFit
                    asynchronous: true
                    mipmap: true
                    visible: !detailImage.visible && !fullImage.visible
                }
                Image {
                    id: detailImage
                    anchors.fill: parent
                    source: stage.detailSource
                    fillMode: Image.PreserveAspectFit
                    asynchronous: true
                    mipmap: true
                    visible: status === Image.Ready && !fullImage.visible
                }
                Image {
                    id: fullImage
                    anchors.fill: parent
                    source: stage.fullSource
                    fillMode: Image.PreserveAspectFit
                    asynchronous: true
                    mipmap: true
                    visible: status === Image.Ready
                }
                Item {
                    id: photoLayer
                    anchors.fill: parent
                }
                // The motion of a Live Photo, on top of the still.
                VideoOutput {
                    id: liveOutput
                    anchors.fill: parent
                    visible: stage.playingLive && liveMedia.playbackState === MediaPlayer.PlayingState
                    fillMode: VideoOutput.PreserveAspectFit
                }
                MediaPlayer {
                    id: liveMedia
                    videoOutput: liveOutput
                    audioOutput: AudioOutput { muted: true }
                    loops: stage.liveLoops
                    onPlaybackStateChanged: if (playbackState === MediaPlayer.StoppedState) d.playingLive = false
                }
            }
        }
    }

    // MARK: The video

    Item {
        anchors.fill: parent
        visible: stage.isVideo
        VideoOutput {
            id: videoSurface
            anchors.fill: parent
            fillMode: VideoOutput.PreserveAspectFit
        }
        MediaPlayer {
            id: videoMedia
            videoOutput: videoSurface
            audioOutput: AudioOutput { muted: stage.muted }
        }
        Image {
            anchors.fill: parent
            visible: !stage.videoPlaying && videoMedia.position === 0
            source: stage.isVideo ? stage.posterSource : ""
            fillMode: Image.PreserveAspectFit
            asynchronous: true
        }
    }

    // MARK: Pointer

    // Wheel: Ctrl zooms, otherwise next/previous when not zoomed (photo viewers on every platform); zoomed in, it pans.
    WheelHandler {
        id: zoomWheel
        target: null
        acceptedModifiers: Qt.ControlModifier
        onWheel: event => stage.zoomTo(stage.zoom * (event.angleDelta.y > 0 ? stage.wheelStep : 1 / stage.wheelStep), zoomWheel.point.position)
    }
    WheelHandler {
        target: null
        acceptedModifiers: Qt.NoModifier
        enabled: stage.zoom <= stage.minimumZoom
        property real accumulated: 0
        onWheel: event => {
            accumulated += event.angleDelta.y + event.angleDelta.x
            if (accumulated <= -120) { accumulated = 0; stage.goNext() }
            else if (accumulated >= 120) { accumulated = 0; stage.goPrevious() }
        }
    }
    PinchHandler {
        id: pinch
        target: null
        property real base: 1
        onActiveChanged: base = stage.zoom
        onActiveScaleChanged: stage.zoomTo(base * activeScale, pinch.centroid.position)
    }
    TapHandler {
        acceptedButtons: Qt.LeftButton
        // A click plays or pauses a video; on a photo it hides the controls or brings them back.
        // A click on one of the controls is that control's alone (the handler sees every click on the stage).
        onTapped: (eventPoint, button) => {
            if (stage.controlAt(eventPoint.position))
                return
            if (stage.isVideo)
                stage.togglePlayback()
            else if (stage.chromeVisible)
                stage.hideChrome()
            else
                stage.showChrome()
        }
        onDoubleTapped: (eventPoint, button) => {
            if (!stage.isVideo && !stage.controlAt(eventPoint.position))
                stage.toggleZoom(eventPoint.position)
        }
    }
    TapHandler { // the mouse's Back button, as on the pages
        acceptedButtons: Qt.BackButton
        onTapped: stage.backRequested()
    }
    HoverHandler {
        // Only a real move brings the controls back: Qt Quick sends the hover again, at the same place, when what is
        // under the pointer changes (the controls fading out), and that would show them again and again.
        property point lastPosition: Qt.point(-1, -1)
        onPointChanged: {
            const position = point.scenePosition
            if (position.x === lastPosition.x && position.y === lastPosition.y)
                return
            lastPosition = position
            stage.showChrome()
        }
    }
    // Drag the photo out as a file (a file manager, a mail, another app) when not zoomed in (SPEC §6.4).
    DragHandler {
        target: null
        enabled: stage.dragEnabled && stage.zoom <= stage.minimumZoom
        acceptedButtons: Qt.LeftButton
        onActiveChanged: if (active) stage.dragStarted()
    }

    // MARK: Over the photo

    Item {
        id: overlayLayer
        anchors.fill: parent
    }

    // The top bar: the viewer's buttons on a shade; in a frameless GNOME window also the header bar.
    Rectangle {
        id: topBarItem
        anchors.left: parent.left
        anchors.right: parent.right
        height: 64
        opacity: stage.chromeVisible ? 1 : 0
        // Shown at once (the Tab key that brings the controls back reaches its buttons), hidden when faded out.
        visible: stage.chromeVisible || opacity > 0
        Behavior on opacity { NumberAnimation { duration: Motion.fade } }
        gradient: Gradient {
            GradientStop { position: 0; color: Qt.rgba(0, 0, 0, 0.55) }
            GradientStop { position: 1; color: "transparent" }
        }
        CsdDragArea {
            anchors.fill: parent
            visible: stage.windowControls
        }
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 12
            anchors.rightMargin: 12
            spacing: 6
            CsdWindowControls {
                visible: stage.csdFrameless && buttons.length > 0
                buttons: Csd.startButtons
                color: "white"
            }
            Rectangle { // window buttons apart from the viewer's own
                visible: stage.csdFrameless && Csd.startButtons.length > 0
                Layout.preferredWidth: 1
                Layout.preferredHeight: 22
                Layout.leftMargin: 4
                Layout.rightMargin: 4
                color: Qt.rgba(1, 1, 1, 0.3)
            }
            RowLayout {
                id: topRow
                Layout.fillWidth: true
                spacing: 6
            }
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
                visible: stage.csdFrameless && stage.endWindowControls && buttons.length > 0
                buttons: Csd.endButtons
                color: "white"
            }
        }
    }

    // Previous / next arrows at the sides.
    StageButton {
        anchors.left: parent.left
        anchors.leftMargin: 16
        anchors.verticalCenter: parent.verticalCenter
        iconId: "back"
        text: qsTr("Previous")
        large: true
        visible: stage.chromeVisible && stage.canGoPrevious
        onClicked: stage.goPrevious()
    }
    StageButton {
        anchors.right: parent.right
        anchors.rightMargin: 16
        anchors.verticalCenter: parent.verticalCenter
        iconId: "forward"
        text: qsTr("Next")
        large: true
        visible: stage.chromeVisible && stage.canGoNext
        onClicked: stage.goNext()
    }

    // The video's transport bar.
    Rectangle {
        anchors.bottom: parent.bottom
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottomMargin: 28 + stage.bottomInset
        width: Math.min(parent.width - 48, 640)
        height: 48
        radius: height / 2
        color: Qt.rgba(0.1, 0.1, 0.1, 0.78)
        visible: stage.isVideo && stage.videoReady && stage.chromeVisible
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 12
            anchors.rightMargin: 16
            spacing: 10
            StageButton {
                iconId: stage.videoPlaying ? "pause" : "play"
                text: stage.videoPlaying ? qsTr("Pause") : qsTr("Play")
                onClicked: stage.togglePlayback()
            }
            Label { textFormat: Text.PlainText; color: "white"; text: App.formatDuration(videoMedia.position / 1000); font: Theme.smallFont }
            Slider {
                Layout.fillWidth: true
                from: 0
                to: Math.max(1, videoMedia.duration)
                value: videoMedia.position
                onMoved: videoMedia.position = value
                Accessible.name: qsTr("Position in the video")
            }
            Label { textFormat: Text.PlainText; color: "white"; text: App.formatDuration(videoMedia.duration / 1000); font: Theme.smallFont }
        }
    }
}
