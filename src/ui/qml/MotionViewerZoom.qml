// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import Nextcloud.Photos

/// d8-quality: the zoom between a grid tile and the viewer (Apple §17.1.4, §17.4 "zoom transitions"): the photo grows
/// out of its tile onto the stage while the backdrop fades in, and shrinks back into its tile when the viewer closes.
/// With Reduce Motion the viewer only fades (Motion.moves is false). The overlay draws the tile's preview (cropped as
/// the tile crops it at the start, the whole photo at the end) and hides itself; the viewer underneath does the rest.
Item {
    id: zoom

    /// The stage colour behind the photo (the viewer's background).
    property color stageColor: "black"
    readonly property bool running: animation.running
    signal finished(bool opening)

    property rect fromRect
    property rect toRect
    property real aspect: 1
    property bool opening: true
    property real progress: 0

    visible: running
    enabled: false

    /// The photo's rectangle when it fits the stage.
    function fitted(aspectRatio) {
        const w = width, h = height
        if (w <= 0 || h <= 0 || aspectRatio <= 0)
            return Qt.rect(0, 0, w, h)
        return w / h > aspectRatio ? Qt.rect((w - h * aspectRatio) / 2, 0, h * aspectRatio, h)
                                   : Qt.rect(0, (h - w / aspectRatio) / 2, w, w / aspectRatio)
    }

    /// Opens from `tile` (in this item's coordinates; an empty rect: no tile, fade only).
    function open(tile, source, aspectRatio) {
        start(true, tile, source, aspectRatio)
    }
    function close(tile, source, aspectRatio) {
        start(false, tile, source, aspectRatio)
    }
    function start(isOpening, tile, source, aspectRatio) {
        animation.stop()
        opening = isOpening
        aspect = aspectRatio > 0 ? aspectRatio : 1
        const stage = fitted(aspect)
        const hasTile = Motion.moves && tile.width > 0 && tile.height > 0
        fromRect = isOpening ? (hasTile ? tile : stage) : stage
        toRect = isOpening ? stage : (hasTile ? tile : stage)
        photo.source = hasTile ? source : ""
        progress = 0
        animation.duration = hasTile ? Motion.slow : Motion.fade
        animation.start()
    }

    // The backdrop: fades in while opening, out while closing.
    Rectangle {
        anchors.fill: parent
        color: zoom.stageColor
        opacity: zoom.opening ? zoom.progress : 1 - zoom.progress
    }

    // The photo, moving between the tile (square crop) and the stage (whole photo).
    Item {
        id: frame
        readonly property real t: zoom.progress
        x: zoom.fromRect.x + (zoom.toRect.x - zoom.fromRect.x) * t
        y: zoom.fromRect.y + (zoom.toRect.y - zoom.fromRect.y) * t
        width: zoom.fromRect.width + (zoom.toRect.width - zoom.fromRect.width) * t
        height: zoom.fromRect.height + (zoom.toRect.height - zoom.fromRect.height) * t
        clip: true
        visible: photo.source.toString().length > 0
        Image {
            id: photo
            anchors.centerIn: parent
            // Covers the frame (as the tile crops it); at the stage's shape the whole photo shows.
            readonly property real coverScale: Math.max(frame.width / zoom.aspect, frame.height)
            width: coverScale * zoom.aspect
            height: coverScale
            asynchronous: false
            cache: true
            fillMode: Image.Stretch
            smooth: true
        }
    }

    NumberAnimation {
        id: animation
        target: zoom
        property: "progress"
        from: 0
        to: 1
        easing.type: zoom.opening ? Motion.enterEasing : Motion.exitEasing
        onFinished: zoom.finished(zoom.opening)
    }
}
