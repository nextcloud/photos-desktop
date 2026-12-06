// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import Nextcloud.Photos

/// The crop tool's frame over the uncropped picture: the area outside darkened, eight handles and the frame itself to
/// drag, thirds while dragging. Handles follow EditRecipe's CropRect.Handle order (0 top left … 7 left, 8 the frame).
Item {
    id: overlay

    required property var model
    required property var canvas

    readonly property rect painted: canvas.paintedRect
    readonly property rect crop: { void model.revision; return model.cropRect }
    readonly property rect frame: Qt.rect(painted.x + crop.x * painted.width, painted.y + crop.y * painted.height,
                                          crop.width * painted.width, crop.height * painted.height)
    property bool dragging: false

    // The darkened outside.
    Rectangle { x: overlay.painted.x; y: overlay.painted.y; width: overlay.painted.width; height: overlay.frame.y - overlay.painted.y; color: "#99000000" }
    Rectangle {
        x: overlay.painted.x; y: overlay.frame.y + overlay.frame.height
        width: overlay.painted.width; height: overlay.painted.y + overlay.painted.height - y; color: "#99000000"
    }
    Rectangle { x: overlay.painted.x; y: overlay.frame.y; width: overlay.frame.x - overlay.painted.x; height: overlay.frame.height; color: "#99000000" }
    Rectangle {
        x: overlay.frame.x + overlay.frame.width; y: overlay.frame.y
        width: overlay.painted.x + overlay.painted.width - x; height: overlay.frame.height; color: "#99000000"
    }

    // The frame, with thirds while dragging.
    Rectangle {
        x: overlay.frame.x; y: overlay.frame.y; width: overlay.frame.width; height: overlay.frame.height
        color: "transparent"
        border.color: "white"
        border.width: 1
        Repeater {
            model: overlay.dragging ? 2 : 0
            Rectangle {
                id: verticalLine
                required property int index
                x: parent.width * (verticalLine.index + 1) / 3; width: 1; height: parent.height; color: "#aaffffff"
            }
        }
        Repeater {
            model: overlay.dragging ? 2 : 0
            Rectangle {
                id: horizontalLine
                required property int index
                y: parent.height * (horizontalLine.index + 1) / 3; height: 1; width: parent.width; color: "#aaffffff"
            }
        }
        MouseArea {
            anchors.fill: parent
            anchors.margins: 14
            cursorShape: Qt.SizeAllCursor
            property point start
            onPressed: mouse => { start = mapToItem(overlay, mouse.x, mouse.y); overlay.dragging = true; overlay.model.beginChange() }
            onPositionChanged: mouse => {
                const p = mapToItem(overlay, mouse.x, mouse.y)
                overlay.model.dragCrop(8, (p.x - start.x) / overlay.painted.width, (p.y - start.y) / overlay.painted.height)
            }
            onReleased: { overlay.dragging = false; overlay.model.endChange(qsTr("Crop")) }
        }
    }

    Repeater {
        model: 8
        Item {
            id: handle
            required property int index
            readonly property real fx: [0, 0.5, 1, 1, 1, 0.5, 0, 0][handle.index]
            readonly property real fy: [0, 0, 0, 0.5, 1, 1, 1, 0.5][handle.index]
            readonly property bool corner: handle.index % 2 === 0
            x: overlay.frame.x + fx * overlay.frame.width - width / 2
            y: overlay.frame.y + fy * overlay.frame.height - height / 2
            width: 28
            height: 28
            Rectangle {
                anchors.centerIn: parent
                width: handle.corner ? 14 : (handle.fy === 0.5 ? 5 : 22)
                height: handle.corner ? 14 : (handle.fy === 0.5 ? 22 : 5)
                radius: 2
                color: "white"
                border.color: "#55000000"
            }
            MouseArea {
                anchors.fill: parent
                cursorShape: [Qt.SizeFDiagCursor, Qt.SizeVerCursor, Qt.SizeBDiagCursor, Qt.SizeHorCursor,
                              Qt.SizeFDiagCursor, Qt.SizeVerCursor, Qt.SizeBDiagCursor, Qt.SizeHorCursor][handle.index]
                property point start
                onPressed: mouse => { start = mapToItem(overlay, mouse.x, mouse.y); overlay.dragging = true; overlay.model.beginChange() }
                onPositionChanged: mouse => {
                    const p = mapToItem(overlay, mouse.x, mouse.y)
                    overlay.model.dragCrop(handle.index, (p.x - start.x) / overlay.painted.width, (p.y - start.y) / overlay.painted.height)
                }
                onReleased: { overlay.dragging = false; overlay.model.endChange(qsTr("Crop")) }
            }
        }
    }
}
