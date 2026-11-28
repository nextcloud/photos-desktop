// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

/// A short message at the bottom of the window (an in-app notification / toast), with an optional action.
Rectangle {
    id: banner
    property var actionHandler: null

    function show(text, actionText, handler) {
        label.text = text
        actionButton.text = actionText || ""
        actionHandler = handler || null
        opacity = 1
        hideTimer.restart()
    }

    // linux-pass: from the label's own width (row.implicitWidth depends on the width through the label's maximum, a
    // loop that left the banner a few pixels wide after a long message), and up to three lines.
    width: Math.min(label.implicitWidth + (actionButton.visible ? actionButton.implicitWidth + 12 : 0) + 32,
                    (parent ? parent.width : 600) - 48)
    height: Math.max(44, row.implicitHeight + 20)
    radius: Theme.isGnome ? 22 : Theme.radius + 4
    color: Theme.dark ? "#3a3a3c" : "#2c2c2e"
    opacity: 0
    visible: opacity > 0
    Behavior on opacity { NumberAnimation { duration: 200 } }

    RowLayout {
        id: row
        anchors.centerIn: parent
        spacing: 12
        Label {
            id: label
            color: "white"
            wrapMode: Text.Wrap
            maximumLineCount: 3
            elide: Text.ElideRight
            Layout.maximumWidth: banner.width - 32 - (actionButton.visible ? actionButton.width + 12 : 0)
        }
        // linux-pass: drawn here (Breeze's flat Button ignores the palette: dark text on the dark banner).
        AbstractButton {
            id: actionButton
            visible: text.length > 0
            hoverEnabled: true
            implicitWidth: actionLabel.implicitWidth + 16
            implicitHeight: 30
            contentItem: Label {
                id: actionLabel
                text: actionButton.text
                color: "#8fd0ff"
                font.weight: Font.DemiBold
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
            }
            background: Rectangle {
                radius: height / 2
                color: actionButton.down ? Qt.rgba(1, 1, 1, 0.2) : actionButton.hovered ? Qt.rgba(1, 1, 1, 0.12) : "transparent"
            }
            onClicked: {
                if (banner.actionHandler)
                    banner.actionHandler()
                banner.opacity = 0
            }
        }
    }

    Timer {
        id: hideTimer
        interval: 4500
        onTriggered: banner.opacity = 0
    }
}
