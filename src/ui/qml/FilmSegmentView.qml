// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Effects
import QtMultimedia
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// One segment of a memory film (Apple §15.1): its picture under the camera's slow move (Ken Burns), shown whole over a
/// blurred copy when filling the frame would cut too much, a clip playing inline, a map flight, or a face lined up for
/// "Through the years". Titles and captions are drawn by the player above the graded pictures.
Item {
    id: view

    required property int index
    required property FilmController film
    /// This segment's layer at the film's time ({segment, opacity, progress, elapsed}), or null when off screen.
    readonly property var filmLayer: {
        const layers = film.layers
        for (let i = 0; i < layers.length; ++i) {
            if (layers[i].segment === index)
                return layers[i]
        }
        return null
    }
    readonly property int position: {
        const layers = film.layers
        for (let i = 0; i < layers.length; ++i) {
            if (layers[i].segment === index)
                return i
        }
        return -1
    }
    readonly property var info: { void film.segmentCount; void film.style; return film.loaded ? film.segment(index) : ({}) }
    readonly property int distance: index - film.currentSegment
    /// Pictures are loaded a little ahead and dropped again behind.
    readonly property bool near: distance >= -1 && distance <= 3
    readonly property bool close: distance >= -1 && distance <= 2
    readonly property var cam: {
        void film.viewportAspect
        void film.reduceMotion
        return filmLayer && (info.kind === "shot" || info.kind === "title") ? film.camera(index, filmLayer.progress) : null
    }

    visible: filmLayer !== null
    opacity: filmLayer ? filmLayer.opacity : 0
    z: position

    // A picture or a clip.
    Item {
        anchors.fill: parent
        visible: view.info.kind === "shot" || view.info.kind === "title"

        Image {
            id: fill
            anchors.fill: parent
            visible: !!view.cam && view.cam.fits && status === Image.Ready
            source: view.near && view.info.small ? view.info.small : ""
            fillMode: Image.PreserveAspectCrop
            asynchronous: true
            sourceSize: Qt.size(256, 256)
            layer.enabled: visible && GraphicsInfo.api !== GraphicsInfo.Software
            layer.effect: MultiEffect {
                blurEnabled: true
                blur: 1
                blurMax: 48
            }
        }
        Rectangle {
            anchors.fill: parent
            visible: fill.visible
            color: Qt.rgba(0, 0, 0, 0.45)
        }
        Item {
            id: placed
            x: view.cam ? -view.cam.x * width : 0
            y: view.cam ? -view.cam.y * height : 0
            width: view.cam ? view.width / view.cam.width : view.width
            height: view.cam ? view.height / view.cam.height : view.height

            Image {
                id: small
                anchors.fill: parent
                source: view.near && view.info.small ? view.info.small : ""
                asynchronous: true
                smooth: true
                visible: !large.visible
            }
            Image {
                id: large
                anchors.fill: parent
                source: view.close && view.info.large ? view.info.large : ""
                asynchronous: true
                smooth: true
                mipmap: true
                visible: status === Image.Ready
            }
            Loader {
                id: clip
                anchors.fill: parent
                active: view.info.kind === "shot" && (view.info.shotKind === "video" || view.info.shotKind === "live")
                        && view.distance >= -1 && view.distance <= 1
                sourceComponent: clipComponent
            }
        }
    }

    Component {
        id: clipComponent
        Item {
            id: clipItem
            readonly property bool live: view.info.shotKind === "live"
            readonly property double elapsed: view.filmLayer ? view.filmLayer.elapsed : 0
            /// A Live Photo's motion plays at the start of its shot, a video for its whole shot.
            readonly property bool wanted: !!view.filmLayer && view.film.playing && elapsed >= 0 && (!live || elapsed <= view.info.clip)
            VideoOutput {
                id: output
                anchors.fill: parent
                fillMode: VideoOutput.Stretch
                visible: mediaPlayer.playbackState !== MediaPlayer.StoppedState && mediaPlayer.position > 0
                         && (!clipItem.live || clipItem.elapsed <= view.info.clip)
            }
            MediaPlayer {
                id: mediaPlayer
                videoOutput: output
                audioOutput: AudioOutput {
                    // The videos' own sound only without music (Live Photos are always muted).
                    muted: view.film.muted || view.film.hasMusic || clipItem.live
                }
            }
            VideoController {
                id: controller
                session: App.session
                player: mediaPlayer
                fileId: clipItem.live ? view.info.livePeer : view.info.fileId
                autoPlay: false
            }
            function sync() {
                if (!controller.ready)
                    return
                if (wanted) {
                    if (Math.abs(mediaPlayer.position / 1000 - elapsed) > 0.4 && mediaPlayer.seekable)
                        mediaPlayer.position = Math.max(0, elapsed * 1000)
                    if (mediaPlayer.playbackState !== MediaPlayer.PlayingState)
                        mediaPlayer.play()
                } else if (mediaPlayer.playbackState === MediaPlayer.PlayingState) {
                    mediaPlayer.pause()
                }
            }
            onWantedChanged: sync()
            Connections {
                target: controller
                function onStatusChanged() { clipItem.sync() }
            }
            Connections {
                target: view.film
                function onSought() { clipItem.sync() }
            }
        }
    }

    // A map flight: without a map service, a night-blue grid with the stops where they are and the route drawn behind
    // the plane.
    Item {
        id: flight
        anchors.fill: parent
        visible: view.info.kind === "flight"
        readonly property var flightData: visible && view.filmLayer ? view.film.flight(view.index, view.filmLayer.progress) : null
        clip: true
        Item {
            id: map
            readonly property var camera: flight.flightData ? flight.flightData.camera : ({ x: 0, y: 0, width: 1, height: 1 })
            x: -camera.x * width
            y: -camera.y * height
            width: flight.width / camera.width
            height: flight.height / camera.height
            Rectangle {
                anchors.fill: parent
                gradient: Gradient {
                    GradientStop { position: 0; color: Qt.rgba(0.01, 0.03, 0.07, 1) }
                    GradientStop { position: 1; color: Qt.rgba(0.04, 0.1, 0.2, 1) }
                }
            }
            Repeater {
                model: 11
                Rectangle {
                    id: meridian
                    required property int index
                    x: map.width * (meridian.index + 1) / 12; width: 1; height: map.height; color: Qt.rgba(1, 1, 1, 0.07)
                }
            }
            Repeater {
                model: 11
                Rectangle {
                    id: parallel
                    required property int index
                    y: map.height * (parallel.index + 1) / 12; height: 1; width: map.width; color: Qt.rgba(1, 1, 1, 0.07)
                }
            }
        }
        Canvas {
            id: route
            anchors.fill: parent
            visible: !!flight.flightData
            onPaint: {
                const ctx = getContext("2d")
                ctx.reset()
                const d = flight.flightData
                if (!d)
                    return
                const c = d.camera
                const p = pt => Qt.point((pt.x - c.x) / c.width * width, (pt.y - c.y) / c.height * height)
                const line = Math.max(3, height / 160)
                ctx.lineCap = "round"
                ctx.lineJoin = "round"
                ctx.beginPath()
                for (let i = 0; i < d.route.length; ++i) {
                    const q = p(d.route[i])
                    if (i === 0) ctx.moveTo(q.x, q.y); else ctx.lineTo(q.x, q.y)
                }
                ctx.strokeStyle = Qt.rgba(0, 0, 0, 0.35)
                ctx.lineWidth = line * 2.2
                ctx.stroke()
                ctx.strokeStyle = "white"
                ctx.lineWidth = line
                ctx.stroke()
                const dot = (q, r, colour) => { ctx.beginPath(); ctx.arc(q.x, q.y, r, 0, 2 * Math.PI); ctx.fillStyle = colour; ctx.fill() }
                for (const stop of [d.from, d.to]) {
                    dot(p(stop), line * 2.2, "white")
                    dot(p(stop), line * 1.3, "#0082c9")
                }
                dot(p(d.plane), line * 1.6, "white")
            }
            Connections {
                target: flight
                function onFlightDataChanged() { if (route.visible) route.requestPaint() }
            }
        }
    }

    // Through the years: the face lined up in a square frame that fills the screen, over a blurred, darkened copy.
    Item {
        id: faceView
        anchors.fill: parent
        visible: view.info.kind === "face"
        clip: true
        readonly property var face: { void view.film.loaded; return visible ? view.film.face(view.index) : null }
        readonly property real side: Math.max(width, height)
        Item {
            id: square
            width: faceView.side
            height: faceView.side
            x: (faceView.width - width) / 2
            y: (faceView.height - height) / 2
            Image {
                id: faceBlur
                anchors.fill: parent
                source: aligned.source
                fillMode: Image.PreserveAspectCrop
                asynchronous: true
                sourceSize: Qt.size(128, 128)
                layer.enabled: GraphicsInfo.api !== GraphicsInfo.Software
                layer.effect: MultiEffect { blurEnabled: true; blur: 1; blurMax: 48; brightness: -0.35 }
            }
            Image {
                id: aligned
                source: faceView.visible && view.near && view.info.large ? view.info.large : ""
                asynchronous: true
                smooth: true
                width: faceView.face ? faceView.face.width : 0
                height: faceView.face ? faceView.face.height : 0
                transform: Matrix4x4 {
                    readonly property var f: faceView.face
                    readonly property real s: faceView.side
                    matrix: f ? Qt.matrix4x4(f.a * s, -f.b * s, 0, f.tx * s,
                                             f.b * s, f.a * s, 0, f.ty * s,
                                             0, 0, 1, 0,
                                             0, 0, 0, 1)
                              : Qt.matrix4x4()
                }
            }
        }
    }
}
