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

    readonly property real maxWidth: (parent ? parent.width : 600) - 48
    width: Math.min(row.implicitWidth + 32, maxWidth)
    height: 44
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
            elide: Text.ElideRight
            // From the window, not the banner: the banner's width follows the row, so a bound to it squeezed the text
            // to nothing (an empty pill; testdata).
            Layout.maximumWidth: banner.maxWidth - 32 - (actionButton.visible ? actionButton.implicitWidth + 12 : 0)
        }
        Button {
            id: actionButton
            visible: text.length > 0
            flat: true
            palette.buttonText: "#8fd0ff"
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
