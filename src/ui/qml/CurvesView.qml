// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import Nextcloud.Photos

/// A tone curve to shape by hand (EDIT-FORMAT §4.4): click to add a point, drag to move it, double-click to remove
/// it. The ends set the black and white points.
Item {
    id: view

    required property var model
    property int channel: 0
    readonly property color curveColor: ["#808080", "#e5484d", "#30a46c", "#3e63dd"][channel]
    readonly property var points: (model.revision, model.curvePoints(channel))
    property int dragIndex: -1

    implicitHeight: width

    function toItem(p) { return Qt.point(p.x * width, (1 - p.y) * height) }
    function pointAt(x, y) {
        for (let i = 0; i < points.length; ++i) {
            const q = toItem(points[i])
            if (Math.abs(q.x - x) < 12 && Math.abs(q.y - y) < 12)
                return i
        }
        return -1
    }

    onPointsChanged: canvas.requestPaint()
    onChannelChanged: canvas.requestPaint()
    onWidthChanged: canvas.requestPaint()

    Rectangle {
        anchors.fill: parent
        color: Theme.dark ? "#1c1c1e" : "#f4f4f5"
        border.color: Theme.separator
        radius: Theme.radius
    }

    Canvas {
        id: canvas
        anchors.fill: parent
        onPaint: {
            const ctx = getContext("2d")
            ctx.reset()
            ctx.strokeStyle = Theme.dark ? "#3a3a3c" : "#d8d8dc"
            ctx.lineWidth = 1
            for (let i = 1; i < 4; ++i) {
                ctx.beginPath(); ctx.moveTo(width * i / 4, 0); ctx.lineTo(width * i / 4, height); ctx.stroke()
                ctx.beginPath(); ctx.moveTo(0, height * i / 4); ctx.lineTo(width, height * i / 4); ctx.stroke()
            }
            ctx.beginPath(); ctx.moveTo(0, height); ctx.lineTo(width, 0); ctx.stroke()
            const samples = view.model.curveSamples(view.channel, 128)
            ctx.strokeStyle = view.channel === 0 ? Theme.text : view.curveColor
            ctx.lineWidth = 2
            ctx.beginPath()
            for (let i = 0; i < samples.length; ++i) {
                const x = i / (samples.length - 1) * width
                const y = (1 - samples[i]) * height
                if (i === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y)
            }
            ctx.stroke()
            for (let i = 0; i < view.points.length; ++i) {
                const q = view.toItem(view.points[i])
                ctx.beginPath()
                ctx.arc(q.x, q.y, 5, 0, 2 * Math.PI)
                ctx.fillStyle = i === view.dragIndex ? Theme.accent : (Theme.dark ? "#1c1c1e" : "white")
                ctx.fill()
                ctx.strokeStyle = view.channel === 0 ? Theme.text : view.curveColor
                ctx.lineWidth = 1.5
                ctx.stroke()
            }
        }
    }

    MouseArea {
        anchors.fill: parent
        preventStealing: true
        onPressed: mouse => {
            view.model.beginChange()
            view.dragIndex = view.pointAt(mouse.x, mouse.y)
            if (view.dragIndex < 0)
                view.dragIndex = view.model.addCurvePoint(view.channel, mouse.x / width, 1 - mouse.y / height)
        }
        onPositionChanged: mouse => {
            if (view.dragIndex >= 0)
                view.model.moveCurvePoint(view.channel, view.dragIndex, Math.max(0, Math.min(1, mouse.x / width)),
                                          Math.max(0, Math.min(1, 1 - mouse.y / height)))
        }
        onReleased: {
            view.dragIndex = -1
            view.model.endChange(qsTr("Curves"))
            canvas.requestPaint()
        }
        onDoubleClicked: mouse => {
            const index = view.pointAt(mouse.x, mouse.y)
            if (index > 0 && index < view.points.length - 1) {
                view.model.beginChange()
                view.model.removeCurvePoint(view.channel, index)
                view.model.endChange(qsTr("Curves"))
            }
        }
    }
}
