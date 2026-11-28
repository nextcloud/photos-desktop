// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import Nextcloud.Photos

/// linux-polish: the empty parts of a GNOME header bar move the window (the compositor does it, after the pointer moved
/// a little, so clicks and double clicks still arrive) and maximise or restore it on a double click. Only in frameless
/// windows (client-side decorations); elsewhere the system's title bar does this.
MouseArea {
    id: area

    readonly property var targetWindow: Window.window
    property point pressPosition
    property bool moving: false

    enabled: Csd.enabled && !!targetWindow && (targetWindow.flags & Qt.FramelessWindowHint) !== 0
    acceptedButtons: Qt.LeftButton

    onPressed: mouse => {
        pressPosition = Qt.point(mouse.x, mouse.y)
        moving = false
    }
    onPositionChanged: mouse => {
        if (!pressed || moving)
            return
        if (Math.abs(mouse.x - pressPosition.x) + Math.abs(mouse.y - pressPosition.y) >= Qt.styleHints.startDragDistance) {
            moving = true
            targetWindow.startSystemMove()
        }
    }
    onDoubleClicked: {
        if (targetWindow.visibility === Window.Maximized)
            targetWindow.showNormal()
        else
            targetWindow.showMaximized()
    }
}
