// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// linux-polish: a libadwaita popover: rounded card with a shadow.

import QtQuick
import QtQuick.Templates as T
import QtQuick.Effects

T.Popup {
    id: control

    implicitWidth: Math.max(implicitBackgroundWidth + leftInset + rightInset,
                            implicitContentWidth + leftPadding + rightPadding)
    implicitHeight: Math.max(implicitBackgroundHeight + topInset + bottomInset,
                             implicitContentHeight + topPadding + bottomPadding)

    padding: 12

    background: Item {
        RectangularShadow {
            anchors.fill: parent
            offset.y: 2
            blur: 14
            radius: AdwTokens.popoverRadius
            color: AdwTokens.shadow
        }
        Rectangle {
            anchors.fill: parent
            radius: AdwTokens.popoverRadius
            color: AdwTokens.popoverBackground
            border.width: 1
            border.color: AdwTokens.dark ? Qt.rgba(1, 1, 1, 0.07) : Qt.rgba(0, 0, 0, 0.08)
        }
    }

    T.Overlay.modal: Rectangle { color: Qt.rgba(0, 0, 0, AdwTokens.dark ? 0.45 : 0.25) }
    T.Overlay.modeless: Rectangle { color: "transparent" }
}
