// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Shapes
import Nextcloud.Photos

/// Painting what to remove (EditRemovePanel): a brush outline follows the pointer over the photo, a drag paints a
/// translucent stroke, releasing it removes the painted area.
Item {
    id: overlay

    required property var model
    required property var canvas
    /// Fraction of the photo's shorter side.
    property real radius: 0.03

    readonly property rect picture: canvas.paintedRect
    readonly property real brush: Math.max(2, overlay.radius * Math.min(picture.width, picture.height))
    property var points: []

    function fraction(p) {
        return Qt.point((p.x - picture.x) / picture.width, (p.y - picture.y) / picture.height)
    }

    Shape {
        anchors.fill: parent
        visible: overlay.points.length > 0
        ShapePath {
            strokeColor: Qt.rgba(1, 0.3, 0.3, 0.55)
            strokeWidth: overlay.brush * 2
            fillColor: "transparent"
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin
            PathPolyline { path: overlay.points }
        }
    }
    Rectangle {
        visible: hover.hovered
        x: hover.point.position.x - width / 2
        y: hover.point.position.y - height / 2
        width: overlay.brush * 2
        height: width
        radius: width / 2
        color: "transparent"
        border.width: 1.5
        border.color: "white"
    }
    HoverHandler {
        id: hover
        cursorShape: Qt.CrossCursor
    }
    DragHandler {
        id: drag
        target: null
        dragThreshold: 0
        onActiveChanged: {
            if (active) {
                const p = centroid.position
                overlay.points = [p]
                overlay.model.beginRemoval(overlay.fraction(p), overlay.radius)
            } else {
                overlay.model.endRemoval()
                overlay.points = []
            }
        }
        onCentroidChanged: {
            if (!active)
                return
            const p = centroid.position
            overlay.points = overlay.points.concat([p])
            overlay.model.extendRemoval(overlay.fraction(p))
        }
    }
    TapHandler {
        // A click removes a dot.
        onTapped: eventPoint => {
            const p = eventPoint.position
            overlay.model.beginRemoval(overlay.fraction(p), overlay.radius)
            overlay.model.endRemoval()
        }
    }
}
