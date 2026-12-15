// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import Nextcloud.Photos

/// linux-polish: a bare header bar for screens without a header of their own (sign-in, lock screen) in a frameless
/// GNOME window: it moves the window and shows the window buttons, over the screen's own background.
Item {
    id: bar

    property color color: Theme.text
    readonly property var targetWindow: Window.window
    readonly property bool active: Csd.enabled && !!targetWindow && (targetWindow.flags & Qt.FramelessWindowHint) !== 0

    visible: active
    height: Theme.headerHeight

    CsdDragArea {
        anchors.fill: parent
    }
    CsdWindowControls {
        anchors.left: parent.left
        anchors.leftMargin: Theme.spacingS
        anchors.verticalCenter: parent.verticalCenter
        buttons: Csd.startButtons
        color: bar.color
    }
    CsdWindowControls {
        anchors.right: parent.right
        anchors.rightMargin: Theme.spacingS
        anchors.verticalCenter: parent.verticalCenter
        buttons: Csd.endButtons
        color: bar.color
    }
}
