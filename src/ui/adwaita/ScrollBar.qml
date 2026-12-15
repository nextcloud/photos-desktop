// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// linux-polish: libadwaita's overlay scroll bar: a thin rounded handle that shows while scrolling and widens under the
// pointer; no trough.

import QtQuick
import QtQuick.Templates as T

T.ScrollBar {
    id: control

    implicitWidth: Math.max(implicitBackgroundWidth + leftInset + rightInset,
                            implicitContentWidth + leftPadding + rightPadding)
    implicitHeight: Math.max(implicitBackgroundHeight + topInset + bottomInset,
                             implicitContentHeight + topPadding + bottomPadding)

    padding: 3
    minimumSize: orientation === Qt.Horizontal ? height / width : width / height
    visible: control.policy !== T.ScrollBar.AlwaysOff
    hoverEnabled: true

    readonly property bool wide: control.hovered || control.pressed

    contentItem: Item {
        implicitWidth: control.interactive ? 8 : 3
        implicitHeight: control.interactive ? 8 : 3
        opacity: control.policy === T.ScrollBar.AlwaysOn || (control.active && control.size < 1.0) ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: AdwTokens.fading(300) } }
        Rectangle {
            anchors.right: control.vertical ? parent.right : undefined
            anchors.bottom: control.horizontal ? parent.bottom : undefined
            width: control.vertical ? (control.wide ? 8 : 3) : parent.width
            height: control.horizontal ? (control.wide ? 8 : 3) : parent.height
            radius: Math.min(width, height) / 2
            color: AdwTokens.fg(control.pressed ? 0.6 : control.wide ? 0.4 : 0.25)
            Behavior on width { NumberAnimation { duration: AdwTokens.moving(100) } }
            Behavior on height { NumberAnimation { duration: AdwTokens.moving(100) } }
        }
    }
}
