// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtCore
import QtQuick
import QtQuick.Controls
import QtQuick.Window
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// The photo frame (SPEC-2026-11-27 §8.8, View › Photo Frame, F5): a full-screen slideshow of an album, a memory or the
/// favourites with cross-fades and a slow drift (cuts with Reduce Motion), an optional clock, from the largest cached
/// previews (works offline), keeping the display awake. Any key or click ends it; ←/→ step, Space pauses.
Window {
    id: frame
    // Right-to-left languages: the whole window mirrors (SPEC §9.2); Icon mirrors the arrows that say a direction.
    LayoutMirroring.enabled: Application.layoutDirection === Qt.RightToLeft
    LayoutMirroring.childrenInherit: true

    property string frameSource: "favorites"
    property string frameKey: ""
    property string frameTitle: ""
    property int index: 0
    property bool paused: false
    /// Which of the two layers is in front.
    property bool frontIsA: true
    signal closeRequested()

    title: !AppLock.locked && frameTitle.length > 0 ? qsTr("Photo Frame – %1").arg(frameTitle) : qsTr("Photo Frame")
    color: "black"
    flags: Qt.Window | Qt.FramelessWindowHint
    width: 1280
    height: 800

    function step(delta) {
        if (session.count === 0)
            return
        index = (index + delta + session.count) % session.count
        show(index)
        advance.restart()
    }
    function show(i) {
        const next = frontIsA ? layerB : layerA
        next.load(i)
    }
    /// The automation hook's view of the frame.
    function automationState() {
        return JSON.stringify({ count: session.count, index: index, awake: session.keepingAwake, clock: frameSettings.showClock,
                                source: (frontIsA ? layerA : layerB).source.toString(), reduceMotion: AmbientLook.reduceMotion })
    }

    Settings {
        id: frameSettings
        category: "frame"
        property int seconds: 10
        property bool showClock: true
        property bool shuffle: true
    }

    FrameSession {
        id: session
        session: App.session
        source: frame.frameSource
        key: frame.frameKey
        shuffle: frameSettings.shuffle
        active: frame.visible
        onLoaded: {
            frame.index = 0
            if (count > 0)
                frame.show(0)
        }
    }

    Timer {
        id: advance
        interval: Math.max(3, frameSettings.seconds) * 1000
        repeat: true
        running: frame.visible && !frame.paused && session.count > 1
        onTriggered: frame.step(1)
    }

    component Layer: Image {
        id: slideLayer
        property int slide: -1
        property int bucket: 4096
        property bool front: false
        anchors.fill: parent
        fillMode: Image.PreserveAspectFit
        asynchronous: true
        cache: false
        smooth: true
        opacity: front ? 1 : 0
        scale: 1
        function load(i) {
            slide = i
            const url = session.sourceAt(i)
            const match = /\/(\d+)\?/.exec(url)
            bucket = match ? parseInt(match[1]) : 4096
            source = url
        }
        onStatusChanged: {
            if (status === Image.Error && slide >= 0) {
                // Offline and not cached at this size: a smaller cached preview.
                const fallback = session.fallbackAt(slide, bucket)
                if (fallback.length > 0) {
                    bucket = bucket > 1024 ? 1024 : 256
                    source = fallback
                }
            } else if (status === Image.Ready && !front) {
                frame.frontIsA = slideLayer === layerA
            }
        }
        Behavior on opacity {
            enabled: !AmbientLook.reduceMotion
            NumberAnimation { duration: Motion.fading(1200); easing.type: Easing.InOutQuad }
        }
        // A slow drift while the photo is in front (not with Reduce Motion).
        NumberAnimation on scale {
            running: slideLayer.front && !AmbientLook.reduceMotion && frame.visible
            from: 1.0; to: 1.04
            duration: advance.interval + 1500
        }
    }

    Layer { id: layerA; front: frame.frontIsA }
    Layer { id: layerB; front: !frame.frontIsA }
    // The next photo, loaded ahead into the image pipeline's memory cache.
    Image {
        visible: false
        asynchronous: true
        source: session.count > 1 ? session.sourceAt(frame.index + 1) : ""
        sourceSize: Qt.size(64, 64)
    }

    Label {
        anchors.centerIn: parent
        visible: session.ready && session.count === 0
        color: Theme.overlayText
        text: qsTr("There are no photos to show.")
        font: Theme.titleFont
    }

    // The clock, bottom left, with a soft shadow so it reads on any photo.
    Column {
        visible: frameSettings.showClock
        anchors.left: parent.left
        anchors.bottom: parent.bottom
        anchors.margins: 48
        spacing: 2
        Label {
            id: clockLabel
            textFormat: Text.PlainText
            color: Theme.overlayText
            font.pixelSize: Math.round(frame.height / 10)
            font.weight: Font.Light
            style: Text.Raised
            styleColor: Theme.overlayTextShadow
        }
        Label {
            id: dateLabel
            textFormat: Text.PlainText
            color: Theme.overlayText
            font.pixelSize: Math.round(frame.height / 40)
            style: Text.Raised
            styleColor: Theme.overlayTextShadow
        }
        Timer {
            interval: 1000
            running: frame.visible && frameSettings.showClock
            repeat: true
            triggeredOnStart: true
            onTriggered: {
                const now = new Date()
                clockLabel.text = now.toLocaleTimeString(Qt.locale(), Locale.ShortFormat)
                dateLabel.text = now.toLocaleDateString(Qt.locale(), "dddd, d MMMM")
            }
        }
    }

    Label {
        visible: frame.paused
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: 32
        color: Theme.overlayText
        //: Shown while the photo frame (slideshow) is paused
        text: qsTr("Paused")
        style: Text.Raised
        styleColor: Theme.overlayTextShadow
    }

    // The pointer hides while nothing moves; a click ends the frame.
    MouseArea {
        id: pointer
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: idle.running ? Qt.ArrowCursor : Qt.BlankCursor
        onPositionChanged: idle.restart()
        onClicked: frame.closeRequested()
        Timer { id: idle; interval: 2000 }
    }

    Item {
        anchors.fill: parent
        focus: true
        Keys.onPressed: event => {
            if (event.key === Qt.Key_Right) frame.step(1)
            else if (event.key === Qt.Key_Left) frame.step(-1)
            else if (event.key === Qt.Key_Space) frame.paused = !frame.paused
            else frame.closeRequested()
            event.accepted = true
        }
    }

    // The app lock covers the frame too (SPEC §8).
    LockScreen {}
}
