// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

/// A short message at the bottom of the window (an in-app notification / toast), with an optional action.
Rectangle {
    id: banner
    property var actionHandler: null
    /// The window this banner is in (Notifier sends a window's messages to its banner).
    readonly property var hostWindow: Window.window

    function show(text, actionText, handler) {
        label.text = text
        actionButton.text = actionText || ""
        actionHandler = handler || null
        opacity = 1
        hideTimer.restart()
    }

    readonly property real maxWidth: (parent ? parent.width : 600) - 48
    // The label's maximum comes from maxWidth (not the banner's width), so this does not loop; up to three lines.
    width: Math.min(row.implicitWidth + 32, maxWidth)
    height: Math.max(44, row.implicitHeight + 20)
    radius: Theme.isGnome ? 22 : Theme.radius + 4
    color: Theme.toastBackground
    opacity: 0
    visible: opacity > 0
    Behavior on opacity { NumberAnimation { duration: Motion.fade } }

    RowLayout {
        id: row
        anchors.centerIn: parent
        spacing: Theme.spacingXl
        Label {
            id: label
            textFormat: Text.PlainText
            color: Theme.overlayText
            wrapMode: Text.Wrap
            maximumLineCount: 3
            elide: Text.ElideRight
            // From the window, not the banner: the banner's width follows the row, so a bound to it squeezed the text
            // to nothing (an empty pill; testdata).
            Layout.maximumWidth: banner.maxWidth - 32 - (actionButton.visible ? actionButton.implicitWidth + 12 : 0)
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
                textFormat: Text.PlainText
                text: actionButton.text
                color: Theme.toastAction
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
