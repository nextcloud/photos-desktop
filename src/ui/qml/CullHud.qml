// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls

/// The short confirmation in the middle after a culling key ("★★★  3 Stars", "Pick"; Apple §15.2).
Rectangle {
    id: hud
    function show(text) {
        label.text = text
        opacity = 1
        hideTimer.restart()
    }
    anchors.centerIn: parent
    width: label.implicitWidth + 48
    height: label.implicitHeight + 28
    radius: 14
    color: Qt.rgba(0.1, 0.1, 0.1, 0.82)
    opacity: 0
    visible: opacity > 0
    Behavior on opacity { NumberAnimation { duration: Motion.fade } }
    Label {
        id: label
        textFormat: Text.PlainText
        anchors.centerIn: parent
        color: Theme.overlayText
        font.pixelSize: Theme.fontSize(22)
        font.weight: Font.DemiBold
    }
    Timer { id: hideTimer; interval: 900; onTriggered: hud.opacity = 0 }
    Accessible.role: Accessible.AlertMessage
    Accessible.name: label.text
}
