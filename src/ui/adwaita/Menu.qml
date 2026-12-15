// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// linux-polish: a libadwaita popover menu: rounded card (12 px) with a shadow and inset, rounded rows.

import QtQuick
import QtQuick.Templates as T
import QtQuick.Effects
import QtQuick.Window

T.Menu {
    id: control

    implicitWidth: Math.max(implicitBackgroundWidth + leftInset + rightInset,
                            implicitContentWidth + leftPadding + rightPadding)
    implicitHeight: Math.max(implicitBackgroundHeight + topInset + bottomInset,
                             implicitContentHeight + topPadding + bottomPadding)

    margins: 6
    padding: 6
    overlap: 0

    delegate: MenuItem { }

    enter: Transition {
        NumberAnimation { property: "opacity"; from: 0; to: 1; duration: AdwTokens.fading(120) }
    }
    exit: Transition {
        NumberAnimation { property: "opacity"; from: 1; to: 0; duration: AdwTokens.fading(100) }
    }

    contentItem: ListView {
        implicitHeight: contentHeight
        model: control.contentModel
        interactive: Window.window ? contentHeight + control.topPadding + control.bottomPadding > control.height : false
        clip: true
        currentIndex: control.currentIndex
    }

    background: Item {
        implicitWidth: 200
        implicitHeight: 40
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

    T.Overlay.modal: Rectangle { color: "transparent" }
    T.Overlay.modeless: Rectangle { color: "transparent" }
}
