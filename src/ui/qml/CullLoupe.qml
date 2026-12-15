// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// One photo of the culling view or of Compare (Apple §15.2, §16.5.2): fitted on black, with a loupe. A click toggles
/// 100 % at the point clicked, press and hold shows 100 % while held, a drag pans the zoomed photo. Zoom and centre come
/// from outside (Compare shares them between its panes); the pane asks for changes with signals. The 1024 px preview,
/// the 4096 px one once zoomed, and the original above that.
Item {
    id: pane

    property var model
    property int index: -1
    /// Relative to "fit"; 1 is the whole photo.
    property real zoom: 1
    /// The point of the photo (fractions) in the middle of the pane.
    property real centerX: 0.5
    property real centerY: 0.5
    property bool showPeaking: false
    property bool showClipping: false
    property var analysis: null
    property bool highlighted: false

    signal zoomRequested(real zoom, real x, real y)
    signal panRequested(real x, real y)
    signal activated()

    readonly property var entry: model && index >= 0 && index < model.count ? model.get(index) : ({})
    readonly property var fileId: entry.fileId || 0
    // linux-pass: item() is undefined for a file that is not in the library (yet).
    readonly property var details: (fileId && App.session ? App.session.item(fileId) : null) || ({})
    readonly property int editsRevision: App.session && App.session.edits ? App.session.edits.revision : 0
    readonly property bool edited: editsRevision >= 0 && !!fileId && !!App.session && !!App.session.edits && App.session.edits.hasEdit(fileId)
    readonly property real naturalWidth: details.width || 1600
    readonly property real naturalHeight: details.height || 1200
    readonly property real fit: Math.min(width / naturalWidth, height / naturalHeight)
    /// 100 %: one photo pixel per screen pixel, at least twice "fit" (domain::CullGeometry::loupeZoom).
    readonly property real loupeZoom: Math.max(2, 1 / (Screen.devicePixelRatio * Math.max(fit, 0.0001)))
    readonly property real shownWidth: naturalWidth * fit * zoom
    readonly property real shownHeight: naturalHeight * fit * zoom
    property string originalPath: ""
    property bool holding: false

    function clamp(value, shown, area) {
        if (shown <= area || shown <= 0)
            return 0.5
        const half = area / 2 / shown
        return Math.min(Math.max(value, half), 1 - half)
    }
    readonly property real cx: clamp(centerX, shownWidth, width)
    readonly property real cy: clamp(centerY, shownHeight, height)

    /// The point of the photo (fractions) under a point of the pane.
    function photoPoint(x, y) {
        return Qt.point(Math.min(Math.max((x - photo.x) / photo.width, 0), 1), Math.min(Math.max((y - photo.y) / photo.height, 0), 1))
    }
    /// The same for the photo fitted (not zoomed): where the pointer would be on the whole photo.
    function fitPoint(x, y) {
        const w = naturalWidth * fit, h = naturalHeight * fit
        return Qt.point(Math.min(Math.max((x - (width - w) / 2) / w, 0), 1), Math.min(Math.max((y - (height - h) / 2) / h, 0), 1))
    }
    function toggleAt(x, y) {
        if (zoom > 1.01) {
            zoomRequested(1, 0.5, 0.5)
        } else {
            const p = photoPoint(x, y)
            zoomRequested(loupeZoom, p.x, p.y)
        }
    }

    clip: true
    onFileIdChanged: {
        originalPath = ""
        // linux-pass: `details` may not be evaluated yet while the item is created.
        const item = fileId && App.session ? App.session.item(fileId) : null
        if (fileId && App.session && !(item && item.isVideo)) {
            const local = App.session.localCopy(fileId)
            if (local.length > 0)
                originalPath = local
        }
    }

    Rectangle { anchors.fill: parent; color: "black" }

    Item {
        id: photo
        width: pane.shownWidth
        height: pane.shownHeight
        x: pane.width / 2 - pane.cx * width
        y: pane.height / 2 - pane.cy * height
        readonly property bool wantsOriginal: pane.zoom > 1.01 && Math.max(width, height) * Screen.devicePixelRatio > 4096
        onWantsOriginalChanged: {
            if (wantsOriginal && pane.originalPath.length === 0 && pane.fileId && !pane.edited)
                App.session.requestOriginal(pane.fileId)
        }

        Image {
            id: small
            anchors.fill: parent
            source: { void pane.editsRevision; return pane.fileId ? pane.model.previewSource(pane.index, 256) : "" }
            fillMode: Image.PreserveAspectFit
            asynchronous: true
            visible: medium.status !== Image.Ready
        }
        Image {
            id: medium
            anchors.fill: parent
            source: { void pane.editsRevision; return pane.fileId ? pane.model.previewSource(pane.index, 1024) : "" }
            fillMode: Image.PreserveAspectFit
            asynchronous: true
            smooth: true
            mipmap: true
            visible: large.status !== Image.Ready
        }
        Image {
            id: large
            anchors.fill: parent
            readonly property bool wanted: pane.zoom > 1.01 || photo.width * Screen.devicePixelRatio > 1100
            source: { void pane.editsRevision; return pane.fileId && wanted ? pane.model.previewSource(pane.index, 4096) : "" }
            fillMode: Image.PreserveAspectFit
            asynchronous: true
            smooth: true
            mipmap: true
            visible: status === Image.Ready && original.status !== Image.Ready
        }
        Image {
            id: original
            anchors.fill: parent
            source: pane.originalPath.length > 0 && !pane.edited && photo.wantsOriginal
                    ? "image://local/" + encodeURIComponent(pane.originalPath) : ""
            fillMode: Image.PreserveAspectFit
            asynchronous: true
            smooth: true
            visible: status === Image.Ready
        }
        CullOverlayItem {
            anchors.fill: parent
            visible: pane.showClipping && !!pane.analysis && pane.analysis.fileId === pane.fileId
            analysis: pane.analysis
            mode: "clipping"
            opacity: 0.85
        }
        CullOverlayItem {
            anchors.fill: parent
            visible: pane.showPeaking && !!pane.analysis && pane.analysis.fileId === pane.fileId
            analysis: pane.analysis
            mode: "peaking"
        }
    }

    Rectangle {
        anchors.fill: parent
        color: "transparent"
        border.width: pane.highlighted ? 2 : 0
        border.color: Theme.accent
    }

    Connections {
        target: App.session
        function onOriginalReady(fileId, path) {
            if (fileId === pane.fileId)
                pane.originalPath = path
        }
    }

    TapHandler {
        acceptedButtons: Qt.LeftButton
        onTapped: eventPoint => {
            pane.activated()
            pane.toggleAt(eventPoint.position.x, eventPoint.position.y)
        }
        // Press and hold: 100 % while held, at the point pressed.
        onLongPressed: {
            pane.activated()
            if (pane.zoom <= 1.01) {
                pane.holding = true
                const p = pane.photoPoint(point.position.x, point.position.y)
                pane.zoomRequested(pane.loupeZoom, p.x, p.y)
            }
        }
        onPressedChanged: {
            if (!pressed && pane.holding) {
                pane.holding = false
                pane.zoomRequested(1, 0.5, 0.5)
            }
        }
    }
    DragHandler {
        target: null
        enabled: pane.zoom > 1.01
        property real startX: 0.5
        property real startY: 0.5
        onActiveChanged: if (active) { startX = pane.cx; startY = pane.cy }
        onTranslationChanged: pane.panRequested(startX - translation.x / pane.shownWidth, startY - translation.y / pane.shownHeight)
    }
    // While held, the loupe follows the pointer.
    HoverHandler {
        enabled: pane.holding
        onPointChanged: if (pane.holding) {
            const p = pane.fitPoint(point.position.x, point.position.y)
            pane.panRequested(p.x, p.y)
        }
    }
}
