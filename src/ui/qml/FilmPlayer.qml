// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtCore
import QtQuick.Dialogs
import QtQuick.Effects
import QtQuick.Layouts
import QtQuick.Shapes
import QtMultimedia
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// A memory played as a film, filling the window (Apple §15.1 MF-1, §16.6): the title card in serif type, pictures
/// cross-fading under slow camera moves, clips inline, map flights for trips, the style's look and music. Controls hide
/// while playing; ← → move between pictures, Space pauses, M mutes, Esc closes. With Reduce Motion the camera stays
/// still and only the dissolves remain.
FocusScope {
    id: player

    readonly property alias film: film
    readonly property alias exporter: exporter
    property bool chromeVisible: true
    signal closeRequested()

    function playMemory(memory) {
        film.loadMemory(memory)
        startWhenLoaded = true
    }
    function playThroughTheYears(person) {
        film.loadThroughTheYears(person)
        startWhenLoaded = true
    }
    function showChrome() {
        chromeVisible = true
        hideTimer.restart()
    }
    function close() {
        film.pause()
        if (exporter.running)
            exporter.cancel()
        closeRequested()
    }
    /// media-finish: for the automation hook: opens the music menu.
    function openMusicMenu() {
        showChrome()
        musicMenu.popup(musicButton, 0, musicButton.height)
    }
    /// For the automation hook.
    function automationState() {
        return JSON.stringify({ loaded: film.loaded, playing: film.playing, time: film.time, duration: film.duration,
                                segment: film.currentSegment, segments: film.segmentCount, style: film.style,
                                soundtrack: film.soundtrack, music: film.musicSource.toString(), problem: film.problem,
                                ownMusic: film.ownMusicTitle, analysingMusic: film.analysingMusic, cutToBeat: film.cutToBeat,
                                reduceMotion: film.reduceMotion, exporting: exporter.running, progress: exporter.progress,
                                phase: exporter.phase, exported: exporter.outputPath, exportError: exporter.error,
                                finished: exporter.finished })
    }

    property bool startWhenLoaded: false
    focus: true
    Accessible.role: Accessible.Animation
    Accessible.name: film.title

    FilmController {
        id: film
        session: App.session
        viewportAspect: stage.width / Math.max(1, stage.height)
        onPlanChanged: {
            if (loaded && player.startWhenLoaded && segmentCount > 0) {
                player.startWhenLoaded = false
                // media-finish: with a screen reader the film starts paused (as the Apple app with VoiceOver), so the
                // player's controls can be read first.
                if (!film.screenReaderActive())
                    play()
                player.showChrome()
            }
        }
        onSegmentChanged: liveRegion.text = describe(currentSegment)
    }

    FilmExporter {
        id: exporter
        controller: film
    }

    // The clock: the film moves on with every frame drawn.
    FrameAnimation {
        running: film.playing
        onTriggered: film.tick()
    }

    // The style's music: starts with the film, follows scrubbing, loops after its end.
    MediaPlayer {
        id: music
        source: film.musicSource
        loops: MediaPlayer.Infinite
        audioOutput: AudioOutput { muted: film.muted }
        function follow() {
            if (film.musicLength > 0 && seekable)
                position = Math.round((film.time % film.musicLength) * 1000)
            if (film.playing && film.hasMusic)
                play()
            else
                pause()
        }
        onMediaStatusChanged: if (mediaStatus === MediaPlayer.LoadedMedia) follow()
    }
    Connections {
        target: film
        function onSought() { music.follow() }
        function onPlayingChanged() { music.follow() }
    }

    // The film pauses when the app goes to the background (and stays paused).
    Connections {
        target: Application
        function onStateChanged() {
            if (Application.state !== Qt.ApplicationActive)
                film.pause()
        }
    }

    Rectangle {
        anchors.fill: parent
        color: "black"
    }

    Item {
        id: stage
        anchors.fill: parent
        clip: true

        readonly property var look: film.look
        readonly property var lookNow: look.animated ? film.lookAt(film.time) : ({ jitterX: 0, jitterY: 0, light: 1, grainX: 0, grainY: 0 })
        readonly property bool grades: look.saturation !== 1 || look.contrast !== 1 || look.brightness !== 0

        // The pictures, graded together; the jittering gate moves them (drawn a little larger, so no edge shows).
        Item {
            id: pictures
            width: stage.width
            height: stage.height
            scale: stage.look.overscan
            x: stage.lookNow.jitterX * stage.height
            y: stage.lookNow.jitterY * stage.height
            layer.enabled: stage.grades && GraphicsInfo.api !== GraphicsInfo.Software
            layer.effect: MultiEffect {
                saturation: Math.max(-1, Math.min(1, stage.look.saturation - 1))
                contrast: Math.max(-1, Math.min(1, stage.look.contrast - 1))
                brightness: stage.look.brightness
            }
            Repeater {
                model: film.loaded ? film.segmentCount : 0
                delegate: FilmSegmentView {
                    width: pictures.width
                    height: pictures.height
                    film: player.film
                }
            }
            // Warmth and faded blacks, as the look's colour matrix does them.
            Rectangle {
                anchors.fill: parent
                z: 100
                visible: stage.look.warmth !== 0
                color: stage.look.warmth > 0 ? "#ff9a2e" : "#2e7bff"
                opacity: Math.abs(stage.look.warmth) * 0.35
            }
            Rectangle {
                anchors.fill: parent
                z: 101
                visible: stage.look.fade > 0
                color: "white"
                opacity: stage.look.fade
            }
        }

        // Titles and captions are not graded.
        Item {
            id: titleCard
            anchors.fill: parent
            readonly property var shown: {
                const layers = film.layers
                for (let i = 0; i < layers.length; ++i) {
                    const s = film.segment(layers[i].segment)
                    if (s.kind === "title" || (s.kind === "face" && layers[i].segment === 0))
                        return layers[i]
                }
                return null
            }
            readonly property real h: Math.min(height, width * 1.25)
            visible: shown !== null
            opacity: shown ? shown.opacity : 0
            Shape {
                anchors.fill: parent
                ShapePath {
                    strokeWidth: -1
                    fillGradient: RadialGradient {
                        centerX: titleCard.width / 2; centerY: titleCard.height / 2
                        focalX: centerX; focalY: centerY
                        centerRadius: titleCard.h * 0.8
                        GradientStop { position: 0; color: Theme.scrimSoft }
                        GradientStop { position: 1; color: "transparent" }
                    }
                    PathRectangle { width: titleCard.width; height: titleCard.height }
                }
            }
            Column {
                id: titleText
                anchors.centerIn: parent
                width: parent.width - 2 * titleCard.h * 0.08
                spacing: titleCard.h * 0.012
                layer.enabled: GraphicsInfo.api !== GraphicsInfo.Software
                layer.effect: MultiEffect {
                    shadowEnabled: true
                    shadowColor: Qt.rgba(0, 0, 0, 0.65)
                    shadowBlur: 0.6
                    shadowVerticalOffset: 0
                    shadowHorizontalOffset: 0
                }
                Text {
                    textFormat: Text.PlainText
                    width: parent.width
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                    maximumLineCount: 2
                    elide: Text.ElideRight
                    fontSizeMode: Text.HorizontalFit
                    minimumPixelSize: Math.max(8, Math.round(titleCard.h * 0.0375))
                    text: film.title
                    color: Theme.overlayText
                    font.family: film.serifFamily
                    font.pixelSize: Math.max(8, Math.round(titleCard.h * 0.075))
                    font.weight: Font.Bold
                }
                Text {
                    textFormat: Text.PlainText
                    width: parent.width
                    visible: text.length > 0
                    horizontalAlignment: Text.AlignHCenter
                    text: film.mode === "throughTheYears" ? qsTr("Through the years").toUpperCase() + (film.subtitle ? " · " + film.subtitle : "")
                                                          : film.subtitle.toUpperCase()
                    color: Theme.overlayText
                    font.pixelSize: Math.max(6, Math.round(titleCard.h * 0.026))
                    font.weight: Font.DemiBold
                    font.letterSpacing: titleCard.h * 0.004
                }
                Text {
                    textFormat: Text.PlainText
                    width: parent.width
                    visible: text.length > 0 && text !== film.title
                    horizontalAlignment: Text.AlignHCenter
                    text: film.place
                    color: Theme.overlayText
                    font.family: film.serifFamily
                    font.italic: true
                    font.pixelSize: Math.max(6, Math.round(titleCard.h * 0.03))
                }
            }
        }

        // A map flight's caption, a face's month, year and age.
        Repeater {
            model: film.layers
            delegate: Text {
                textFormat: Text.PlainText
                required property var modelData
                readonly property var info: film.segment(modelData.segment)
                readonly property var face: info.kind === "face" && modelData.segment > 0 ? film.face(modelData.segment) : null
                readonly property real h: Math.min(stage.height, stage.width * 1.25)
                visible: text.length > 0
                opacity: modelData.opacity
                anchors.horizontalCenter: parent.horizontalCenter
                y: stage.height - h * 0.12 - height
                horizontalAlignment: Text.AlignHCenter
                text: info.kind === "flight" ? info.caption
                      : face ? [face.caption, face.age].filter(s => s && s.length > 0).join(" · ") : ""
                color: Theme.overlayText
                style: Text.Raised
                styleColor: Qt.rgba(0, 0, 0, 0.5)
                font.family: film.serifFamily
                font.weight: Font.DemiBold
                font.pixelSize: Math.max(8, Math.round(h * 0.04))
            }
        }

        // The look over the whole frame: flickering light, dark corners, grain.
        Rectangle {
            anchors.fill: parent
            color: "black"
            opacity: 1 - stage.lookNow.light
            visible: opacity > 0
        }
        Shape {
            anchors.fill: parent
            visible: stage.look.vignette > 0
            readonly property real half: Math.hypot(width, height) / 2
            ShapePath {
                strokeWidth: -1
                fillGradient: RadialGradient {
                    centerX: stage.width / 2; centerY: stage.height / 2
                    focalX: centerX; focalY: centerY
                    centerRadius: Math.hypot(stage.width, stage.height) / 2 * 1.05
                    GradientStop { position: 0.45 / 1.05; color: "transparent" }
                    GradientStop { position: 1; color: Qt.rgba(0, 0, 0, Math.min(1, stage.look.vignette * 0.85)) }
                }
                PathRectangle { width: stage.width; height: stage.height }
            }
        }
        Canvas {
            id: grainSource
            width: 256
            height: 256
            visible: false
            property string url: ""
            onPaint: {
                const ctx = getContext("2d")
                const data = ctx.createImageData(width, height)
                for (let i = 0; i < data.data.length; i += 4) {
                    const v = Math.floor(Math.random() * 256)
                    data.data[i] = v; data.data[i + 1] = v; data.data[i + 2] = v; data.data[i + 3] = 255
                }
                ctx.drawImage(data, 0, 0)
                url = toDataURL("image/png")
            }
            Component.onCompleted: requestPaint()
        }
        Image {
            readonly property real pixel: Math.max(1, stage.height / 540)
            visible: stage.look.grain > 0 && grainSource.url.length > 0
            source: visible ? grainSource.url : ""
            fillMode: Image.Tile
            x: -stage.lookNow.grainX * 256 * pixel
            y: -stage.lookNow.grainY * 256 * pixel
            width: stage.width / pixel + 512
            height: stage.height / pixel + 512
            scale: pixel
            transformOrigin: Item.TopLeft
            opacity: Math.min(1, stage.look.grain * 0.55) * 0.3
            smooth: false
        }

        // Fades in from black and out to black at the end.
        Rectangle {
            anchors.fill: parent
            color: "black"
            opacity: film.loaded ? 1 - film.brightness : 1
        }
    }

    // Loading, nothing to play.
    BusyIndicator {
        anchors.centerIn: parent
        running: film.loading
        visible: running
    }
    Label {
        textFormat: Text.PlainText
        anchors.centerIn: parent
        width: Math.min(parent.width - 48, 460)
        visible: film.problem.length > 0
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.Wrap
        color: Theme.overlayText
        text: film.problem
        font: Theme.titleFont
    }

    // At the end: play again or export.
    Column {
        anchors.centerIn: parent
        spacing: Theme.spacingXl
        visible: film.ended && !exportPanel.visible
        Button {
            anchors.horizontalCenter: parent.horizontalCenter
            text: qsTr("Play Again")
            icon.source: Theme.iconSource("play")
            highlighted: true
            onClicked: film.play()
        }
        Button {
            anchors.horizontalCenter: parent.horizontalCenter
            text: qsTr("Export Video…")
            icon.source: Theme.iconSource("download")
            visible: film.mode === "memory"
            onClicked: exportPanel.open()
        }
    }

    MouseArea {
        anchors.fill: parent
        hoverEnabled: true
        acceptedButtons: Qt.LeftButton
        onPositionChanged: player.showChrome()
        onClicked: player.chromeVisible ? (player.chromeVisible = false) : player.showChrome()
        onDoubleClicked: film.togglePlaying()
    }

    Timer {
        id: hideTimer
        interval: 3500
        onTriggered: if (film.playing && !styleMenu.visible && !musicMenu.visible) player.chromeVisible = false
    }

    // Top bar: close, title; mute, style, music, export.
    Rectangle {
        id: topBar
        anchors.left: parent.left
        anchors.right: parent.right
        height: 56
        opacity: player.chromeVisible || !film.playing ? 1 : 0
        visible: opacity > 0
        Behavior on opacity { NumberAnimation { duration: Motion.fade } }
        gradient: Gradient {
            GradientStop { position: 0; color: Qt.rgba(0, 0, 0, 0.55) }
            GradientStop { position: 1; color: "transparent" }
        }
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: Theme.spacingXl
            anchors.rightMargin: Theme.spacingXl
            spacing: Theme.spacingS
            ViewerButton {
                iconId: "close"
                text: qsTr("Close")
                onClicked: player.close()
            }
            Label {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                text: film.title
                color: Theme.overlayText
                elide: Text.ElideRight
                font.weight: Font.DemiBold
            }
            ViewerButton {
                iconId: film.muted ? "mute" : "volume"
                text: film.muted ? qsTr("Unmute") : qsTr("Mute")
                onClicked: film.muted = !film.muted
            }
            ViewerButton {
                id: styleButton
                iconId: "wand"
                text: film.mode === "memory" ? qsTr("Film Style") : qsTr("Speed")
                onClicked: styleMenu.visible ? styleMenu.close() : styleMenu.popup(styleButton, 0, styleButton.height)
            }
            ViewerButton {
                id: musicButton
                iconId: "film"
                text: qsTr("Music")
                visible: film.mode === "memory"
                onClicked: musicMenu.visible ? musicMenu.close() : musicMenu.popup(musicButton, 0, musicButton.height)
            }
            ViewerButton {
                iconId: "download"
                text: qsTr("Export Video…")
                visible: film.mode === "memory"
                enabled: film.loaded && film.segmentCount > 0
                onClicked: exportPanel.open()
            }
        }
    }

    Menu {
        id: styleMenu
        Repeater {
            model: film.mode === "memory" ? film.styles : []
            delegate: MenuItem {
                required property var modelData
                text: modelData.label
                checkable: true
                checked: film.style === modelData.id
                onTriggered: film.style = modelData.id
            }
        }
        Repeater {
            //: Speed of a film: slow
            model: film.mode === "throughTheYears" ? [{ id: "slow", label: qsTr("Slow") }, { id: "normal", label: qsTr("Normal") },
                                                      { id: "fast", label: qsTr("Fast") }] : []
            delegate: MenuItem {
                required property var modelData
                text: modelData.label
                checkable: true
                checked: film.speed === modelData.id
                onTriggered: film.speed = modelData.id
            }
        }
        MenuSeparator {}
        MenuItem {
            text: qsTr("Set Birthday…")
            visible: film.mode === "throughTheYears"
            height: visible ? implicitHeight : 0
            onTriggered: birthdayDialog.open()
        }
        MenuItem {
            text: qsTr("Reduce Motion")
            checkable: true
            checked: film.reduceMotion
            onTriggered: film.reduceMotion = !film.reduceMotion
        }
    }

    Menu {
        id: musicMenu
        MenuItem {
            text: qsTr("Style’s Music")
            checkable: true
            checked: film.soundtrack === "style"
            onTriggered: film.soundtrack = "style"
        }
        // media-finish: the user's own music for this memory (cut to its beat).
        MenuItem {
            text: film.ownMusicTitle
            visible: film.hasOwnMusic
            height: visible ? implicitHeight : 0
            checkable: true
            checked: film.soundtrack === "own"
            onTriggered: film.soundtrack = "own"
        }
        MenuItem {
            text: qsTr("No Music")
            checkable: true
            checked: film.soundtrack === "none"
            onTriggered: film.soundtrack = "none"
        }
        MenuSeparator {}
        MenuItem {
            text: qsTr("Choose Music…")
            onTriggered: musicDialog.open()
        }
    }

    FileDialog {
        id: musicDialog
        title: qsTr("Choose Music")
        currentFolder: StandardPaths.writableLocation(StandardPaths.MusicLocation)
        nameFilters: [qsTr("Audio files (*.mp3 *.m4a *.aac *.wav *.flac *.ogg *.opus)"), qsTr("All files (*)")]
        onAccepted: film.chooseMusic(selectedFile)
    }

    // Bottom bar: previous, play/pause, next, the scrubber with elapsed and total time.
    Rectangle {
        id: bottomBar
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: 96
        opacity: topBar.opacity
        visible: opacity > 0 && film.loaded && film.segmentCount > 0
        gradient: Gradient {
            GradientStop { position: 0; color: "transparent" }
            GradientStop { position: 1; color: Qt.rgba(0, 0, 0, 0.6) }
        }
        ColumnLayout {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.margins: Theme.spacingXxl
            spacing: Theme.spacingXs
            RowLayout {
                Layout.alignment: Qt.AlignHCenter
                spacing: 24
                ViewerButton {
                    iconId: "back"
                    text: qsTr("Previous")
                    onClicked: film.previous()
                }
                ViewerButton {
                    large: true
                    iconId: film.playing ? "pause" : "play"
                    //: Button: pauses the film
                    text: film.playing ? qsTr("Pause") : qsTr("Play")
                    onClicked: film.togglePlaying()
                }
                ViewerButton {
                    iconId: "forward"
                    text: qsTr("Next")
                    onClicked: film.next()
                }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.spacingL
                Label {
                    textFormat: Text.PlainText
                    text: film.timeText(scrubber.pressed ? scrubber.value : film.time)
                    color: Theme.overlayText
                    font: Theme.smallFont
                }
                Slider {
                    id: scrubber
                    Layout.fillWidth: true
                    from: 0
                    to: Math.max(0.1, film.duration)
                    value: film.time
                    focusPolicy: Qt.NoFocus
                    //: Slider: where in the film the playback is
                    Accessible.name: qsTr("Position")
                    onMoved: film.seek(value)
                }
                Label {
                    textFormat: Text.PlainText
                    text: film.timeText(film.duration)
                    color: Theme.overlayText
                    font: Theme.smallFont
                }
            }
        }
    }

    // Export as video (MF-2).
    Popup {
        id: exportPanel
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: 420
        padding: 20
        closePolicy: exporter.running ? Popup.NoAutoClose : Popup.CloseOnEscape | Popup.CloseOnPressOutside
        onOpened: film.pause()
        contentItem: ColumnLayout {
            spacing: Theme.spacingXl
            Label {
                text: qsTr("Export Video")
                font: Theme.headingFont
            }
            Label {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: Theme.secondaryText
                //: %1 is a whole sentence about the film's sound, such as "The film is saved without sound."
                text: exporter.soundNote.length > 0 ? qsTr("%1 The film is saved in your Videos folder.").arg(exporter.soundNote)
                                                    : qsTr("The film is saved in your Videos folder.")
            }
            GridLayout {
                columns: 2
                enabled: !exporter.running
                Label { text: qsTr("Size:") }
                ComboBox {
                    Layout.fillWidth: true
                    model: [qsTr("1080p (1920 × 1080)"), qsTr("720p (1280 × 720)")]
                    currentIndex: exporter.resolution === 720 ? 1 : 0
                    onActivated: index => exporter.resolution = index === 1 ? 720 : 1080
                }
                Label { text: qsTr("Format:"); visible: exporter.codecs.length > 1 }
                ComboBox {
                    Layout.fillWidth: true
                    visible: exporter.codecs.length > 1
                    model: exporter.codecs.map(c => c === "hevc" ? qsTr("HEVC (smaller)") : qsTr("H.264 (most compatible)"))
                    currentIndex: Math.max(0, exporter.codecs.indexOf(exporter.codec))
                    onActivated: index => exporter.codec = exporter.codecs[index]
                }
            }
            ProgressBar {
                Layout.fillWidth: true
                visible: exporter.running || exporter.finished
                value: exporter.progress
            }
            Label {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                visible: text.length > 0
                wrapMode: Text.Wrap
                color: exporter.error.length > 0 ? Theme.danger : Theme.secondaryText
                text: exporter.error.length > 0 ? exporter.error
                      : exporter.running ? exporter.phase
                      : exporter.finished ? qsTr("Saved as “%1”.").arg(exporter.outputPath.split("/").pop()) : ""
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                spacing: Theme.spacingM
                Button {
                    text: Theme.isWindows ? qsTr("Show in Explorer") : Theme.isMac ? qsTr("Show in Finder") : qsTr("Show in File Manager")
                    visible: exporter.finished
                    onClicked: exporter.showInFolder()
                }
                Button {
                    text: qsTr("Save to Nextcloud")
                    visible: exporter.finished
                    onClicked: {
                        const copy = exporter.uploadCopy()
                        if (copy.length > 0 && Uploads.upload([copy]) > 0)
                            Notifier.showMessage(qsTr("Uploading the video to your Nextcloud."))
                        exportPanel.close()
                    }
                }
                Button {
                    text: exporter.running ? qsTr("Cancel") : qsTr("Close")
                    onClicked: exporter.running ? exporter.cancel() : exportPanel.close()
                }
                Button {
                    text: qsTr("Export")
                    highlighted: true
                    visible: !exporter.running && !exporter.finished
                    onClicked: exporter.start()
                }
            }
        }
    }

    Dialog {
        id: birthdayDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: qsTr("Birthday of %1").arg(film.title)
        standardButtons: Dialog.Cancel | Dialog.Ok
        onOpened: { birthdayField.text = film.birthday; birthdayField.forceActiveFocus() }
        onAccepted: film.birthday = birthdayField.text.trim()
        ColumnLayout {
            width: 320
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("With a birthday, the film shows the age under each face. It is kept on this computer only.")
            }
            TextField {
                id: birthdayField
                Layout.fillWidth: true
                placeholderText: qsTr("YYYY-MM-DD")
                Accessible.name: qsTr("Birthday (year-month-day)")
                onAccepted: birthdayDialog.accept()
            }
        }
    }

    // VoiceOver/Narrator: the segment on screen is described.
    Text {
        id: liveRegion
        textFormat: Text.PlainText
        visible: false
        Accessible.role: Accessible.StaticText
        Accessible.name: text
    }

    Keys.onPressed: event => {
        if (exportPanel.visible || birthdayDialog.visible)
            return
        switch (event.key) {
        case Qt.Key_Escape: player.close(); break
        case Qt.Key_Space: film.togglePlaying(); player.showChrome(); break
        case Qt.Key_Left: film.previous(); player.showChrome(); break
        case Qt.Key_Right: film.next(); player.showChrome(); break
        case Qt.Key_M: film.muted = !film.muted; break
        default: return
        }
        event.accepted = true
    }

    Component.onCompleted: forceActiveFocus()
}
