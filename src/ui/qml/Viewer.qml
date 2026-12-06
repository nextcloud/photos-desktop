// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtCore
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtMultimedia
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// The viewer (Apple §7.2, §17.1): the photo as a stage on black, progressive loading (cached tile → 1024 → 4096 →
/// original), videos and Live Photos, an info panel, a filmstrip. The stage itself — zoom and pan, paging, the controls
/// that step aside while you look — is ViewerStage.qml, shared with the other viewers.
FocusScope {
    id: viewer
    // d8-quality: the viewer's controls have keys (arrows, Space, Escape, F, I, E, T, Delete), and are in the Tab order
    // while they show (StageButton).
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
    readonly property var details: { void photoFacts.mediaRevision; return currentFileId && App.session ? App.session.item(currentFileId) : ({}) }
    readonly property bool isVideo: !!current.isVideo
    readonly property string title: details.timestamp ? App.formatDate(details.timestamp, true) : ""
    // Editing (D5): an edited photo shows its rendition (from the previews; the original file is not edited).
    readonly property int editsRevision: App.session && App.session.edits ? App.session.edits.revision : 0
    readonly property bool edited: editsRevision >= 0 && !!currentFileId && !!App.session && !!App.session.edits
                                   && App.session.edits.hasEdit(currentFileId)

    readonly property alias chromeVisible: stage.chromeVisible
    // viewer: the filmstrip along the bottom (T or its button; remembered), shown and hidden with the other controls.
    readonly property bool filmstripShown: viewerSettings.filmstrip && !!model && model.count > 1
    // linux-polish: the window buttons of a frameless GNOME window sit in the window's top-right corner: over the photo,
    // or in the info panel's header when it is open (never next to the panel's own close button).
    readonly property bool csdFrameless: Csd.enabled && !!Window.window && (Window.window.flags & Qt.FramelessWindowHint) !== 0
    readonly property alias zoom: stage.zoom
    property string originalPath: ""
    property real originalProgress: 0
    readonly property alias playingLive: stage.playingLive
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
        const player = stage.player
        return JSON.stringify({ status: video.status, message: video.message, mediaStatus: player.mediaStatus,
                                playing: stage.videoPlaying, position: player.position,
                                duration: player.duration, streamed: video.bytesStreamed(), error: player.errorString })
    }
    // testdata: plays the motion of a Live Photo (the Live button; automation "live-play").
    function playLive() {
        if (!details.isLivePhoto)
            return false
        if (livePath.length === 0) {
            const cached = App.session.cachedOriginal(details.livePhotoPeer)
            if (cached.length > 0)
                livePath = cached
            else
                App.session.requestOriginal(details.livePhotoPeer) // the stage plays it when it is there
        }
        stage.playLive()
        return true
    }
    /// media-finish: for the automation hook: how an edited photo is drawn.
    function gpuState() {
        return JSON.stringify({ edited: viewer.edited, available: gpuEdit.available, engaged: gpuEdit.engaged,
                                ready: gpuEdit.ready, bucket: gpuEdit.shownBucket, large: stage.detailStatus === Image.Ready })
    }
    function liveState() {
        const livePlayer = stage.livePlayer
        return JSON.stringify({ isLivePhoto: !!details.isLivePhoto, peer: details.livePhotoPeer || 0, playing: playingLive,
                                path: livePath, mediaStatus: livePlayer.mediaStatus, position: livePlayer.position,
                                duration: livePlayer.duration, error: livePlayer.errorString })
    }
    function showChrome() { stage.showChrome() }
    /// The picture of the photo shown in a preview size (again when its edits change).
    function preview(size) {
        void editsRevision
        return currentFileId && model ? model.previewSource(currentIndex, size) : ""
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
        id: photoFacts
        session: App.session
        // Read only while the panel shows them (the exposure line may ask the server).
        fileId: viewer.infoVisible ? viewer.currentFileId : 0
    }

    // The stage fits the new photo itself (ViewerStage.itemKey).
    onCurrentFileIdChanged: {
        originalPath = ""
        originalProgress = 0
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
        Behavior on color { ColorAnimation { duration: 400 } } // no Motion token this long
    }

    RowLayout {
        anchors.fill: parent
        spacing: 0

        ViewerStage {
            id: stage
            Layout.fillWidth: true
            Layout.fillHeight: true
            automationName: "library"

            itemKey: viewer.currentFileId
            isVideo: viewer.isVideo
            // Editing (D5): an edited photo has the size its edits give it.
            naturalSize: viewer.edited
                ? App.session.edits.editedSize(viewer.currentFileId, viewer.details.width || 1600, viewer.details.height || 1200)
                : Qt.size(viewer.details.width || 1600, viewer.details.height || 1200)
            // 1. Whatever the grid already had (instant), 2. 1024, 3. 4096 when large or zoomed, 4. the original.
            readonly property bool largeWanted: photoWidth * Screen.devicePixelRatio > 1100 || zoom > 1.2
            previewSource: viewer.isVideo ? "" : viewer.preview(256)
            source: viewer.isVideo ? "" : viewer.preview(1024)
            // media-finish: no large CPU rendition while the GPU draws the edited photo.
            detailSource: !viewer.isVideo && largeWanted && !gpuEdit.engaged ? viewer.preview(4096) : ""
            fullSource: viewer.originalPath.length > 0 && !viewer.isVideo && !viewer.edited
                        ? "image://local/" + encodeURIComponent(viewer.originalPath) : ""
            // media-finish: an edited photo drawn by the GPU renderer (same shader as the editor); the CPU
            // renditions stay underneath until it is ready, and are used when the GPU can't be.
            photoOverlay: EditViewerGpu {
                id: gpuEdit
                anchors.fill: parent
                session: App.session
                fileId: viewer.edited && !viewer.isVideo ? viewer.currentFileId : 0
                revision: viewer.editsRevision
                bucket: stage.largeWanted ? 4096 : 1024
                visible: ready
            }
            // Load the original when zoomed past what the 4096 preview holds.
            onZoomChanged: {
                if (zoom > 2 && viewer.originalPath.length === 0 && viewer.currentFileId && !viewer.isVideo)
                    App.session.requestOriginal(viewer.currentFileId)
            }

            // Live Photo motion, on top of the still.
            liveSource: viewer.livePath.length > 0 ? App.fileUrl(viewer.livePath) : ""
            // edit2: Loop and Bounce repeat the motion (Bounce plays forwards again: Qt plays no video backwards).
            liveLoops: {
                void viewer.editsRevision
                return ["loop", "bounce"].includes(App.session.edits.liveEffect(viewer.currentFileId)) ? MediaPlayer.Infinite : 1
            }

            // A video: streamed in byte ranges, from a cached original, or as the server's rendition (VideoController).
            posterSource: viewer.isVideo ? viewer.preview(1024) : ""
            videoReady: video.ready

            canGoPrevious: viewer.currentIndex > 0
            canGoNext: !!viewer.model && viewer.currentIndex < viewer.model.count - 1
            onPrevious: viewer.previous()
            onNext: viewer.next()
            onBackRequested: viewer.closeRequested()
            // win-shell: drag the photo out as a file (a file manager, a mail, another app) when not zoomed in (SPEC §6.4).
            dragEnabled: !viewer.isVideo && !!viewer.currentFileId
            onDragStarted: if (App.session) PhotoDrag.start(stage, App.session, [viewer.currentFileId])

            holdChrome: moreMenu.visible || filmstrip.hovered
            bottomInset: filmstrip.visible ? filmstrip.height : 0
            // linux-polish: in a frameless GNOME window the top bar is the header bar; the window's end buttons are in
            // the info panel's header while it is open.
            windowControls: true
            endWindowControls: !viewer.infoVisible

            VideoController {
                id: video
                session: App.session
                player: stage.player
                fileId: viewer.isVideo ? viewer.currentFileId : 0
            }
            ColumnLayout {
                anchors.centerIn: parent
                readonly property bool waiting: video.status === "loading" || video.status === "preparing"
                    || (video.status === "streaming" && (stage.player.mediaStatus === MediaPlayer.LoadingMedia
                                                         || stage.player.mediaStatus === MediaPlayer.StalledMedia
                                                         || stage.player.mediaStatus === MediaPlayer.BufferingMedia))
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

            // viewer: the filmstrip (shared with the culling view), over the photo with the other controls.
            Filmstrip {
                id: filmstrip
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: 84
                visible: viewer.filmstripShown && opacity > 0
                opacity: stage.chromeVisible ? 1 : 0
                Behavior on opacity { NumberAnimation { duration: Motion.fade } }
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
                Behavior on anchors.bottomMargin { NumberAnimation { duration: Motion.normal } }
                mark: {
                    if (!AppWindow.cull)
                        return ({})
                    void AppWindow.cull.actions.revision
                    return viewer.currentFileId ? AppWindow.cull.actions.mark(viewer.currentFileId) : ({})
                }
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

            topBar: [
                StageButton {
                    iconId: "back"
                    text: qsTr("Back to Library")
                    onClicked: viewer.closeRequested()
                },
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
                },
                StageButton {
                    visible: !!viewer.details.isLivePhoto
                    iconId: "live"
                    text: qsTr("Play Live Photo")
                    checked: viewer.playingLive
                    onClicked: viewer.playLive()
                },
                StageButton {
                    // Editing (D5)
                    visible: !viewer.isVideo
                    iconId: "edit"
                    text: qsTr("Edit")
                    onClicked: Navigator.openEditor(viewer.currentFileId)
                },
                StageButton {
                    iconId: viewer.current.isFavorite ? "favorite-filled" : "favorite"
                    text: viewer.current.isFavorite ? qsTr("Remove from Favorites") : qsTr("Add to Favorites")
                    onClicked: viewer.toggleFavorite()
                },
                StageButton {
                    iconId: "info"
                    text: viewer.infoVisible ? qsTr("Hide Info (I)") : qsTr("Show Info (I)")
                    checked: viewer.infoVisible
                    onClicked: viewer.infoToggled()
                },
                StageButton {
                    visible: !!viewer.model && viewer.model.count > 1
                    iconId: "grid"
                    text: viewerSettings.filmstrip ? qsTr("Hide Filmstrip (T)") : qsTr("Show Filmstrip (T)")
                    checked: viewerSettings.filmstrip
                    onClicked: viewer.toggleFilmstrip()
                },
                StageButton {
                    iconId: "download"
                    text: qsTr("Export…")
                    onClicked: Commands.all.exportSelection.trigger()
                },
                StageButton {
                    iconId: "trash"
                    text: qsTr("Delete…")
                    visible: viewer.details.canDelete !== false
                    onClicked: Navigator.confirmDelete([viewer.currentFileId])
                },
                StageButton {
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
            ]
        }

        InfoPanel {
            Layout.fillHeight: true
            Layout.preferredWidth: 320
            visible: viewer.infoVisible
            details: viewer.details
            facts: photoFacts
            windowControls: viewer.csdFrameless && Csd.endButtons.length > 0
            onCloseRequested: viewer.infoToggled()
            onNavigateRequested: (target, args) => viewer.openCollection(target, args)
            onAdjustDateRequested: Navigator.adjustDate([viewer.currentFileId])
            onAdjustLocationRequested: Navigator.adjustLocation([viewer.currentFileId])
        }
    }

    Keys.onPressed: event => {
        // photographer: P X U 0–5 rate the photo shown, then the next one with auto-advance (Apple §15.2).
        if (AppWindow.cull && AppWindow.cull.viewerKey(event, viewer)) {
            event.accepted = true
            return
        }
        // The stage's keys: ←/→, + − 0 1, Escape when zoomed in, Space on a video; any key brings the controls back.
        if (stage.handleKey(event))
            return
        switch (event.key) {
        case Qt.Key_Home: viewer.currentIndex = 0; break
        case Qt.Key_End: if (viewer.model) viewer.currentIndex = viewer.model.count - 1; break
        case Qt.Key_Back: // the keyboard's or the mouse driver's Back key
        case Qt.Key_Escape:
        case Qt.Key_Space: viewer.closeRequested(); break
        case Qt.Key_Delete:
        case Qt.Key_Backspace: Navigator.confirmDelete([viewer.currentFileId]); break
        case Qt.Key_I: if (!(event.modifiers & Qt.ControlModifier)) viewer.infoToggled(); else return; break
        case Qt.Key_T: if (!(event.modifiers & (Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier))) viewer.toggleFilmstrip(); else return; break
        case Qt.Key_Return:
        case Qt.Key_Enter: if (!viewer.isVideo) Navigator.openEditor(viewer.currentFileId); break // Editing (D5)
        default: return
        }
        event.accepted = true
    }

    Component.onCompleted: forceActiveFocus()
}
