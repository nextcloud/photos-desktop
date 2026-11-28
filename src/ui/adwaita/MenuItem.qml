// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// linux-polish: a row of a libadwaita popover menu: 34 px, 6 px corners, a faint tint under the pointer, a check mark
// for checkable rows.

import QtQuick
import QtQuick.Templates as T
import QtQuick.Controls.impl

T.MenuItem {
    id: control

    implicitWidth: Math.max(implicitBackgroundWidth + leftInset + rightInset,
                            implicitContentWidth + leftPadding + rightPadding)
    implicitHeight: Math.max(implicitBackgroundHeight + topInset + bottomInset,
                             implicitContentHeight + topPadding + bottomPadding,
                             implicitIndicatorHeight + topPadding + bottomPadding)

    padding: 6
    leftPadding: 12
    rightPadding: 12
    spacing: 8
    hoverEnabled: true

    icon.width: 16
    icon.height: 16
    icon.color: control.palette.windowText

    contentItem: IconLabel {
        readonly property real arrowPadding: control.subMenu && control.arrow ? control.arrow.width + control.spacing : 0
        readonly property real indicatorPadding: control.checkable && control.indicator ? control.indicator.width + control.spacing : 0
        leftPadding: !control.mirrored ? indicatorPadding : arrowPadding
        rightPadding: control.mirrored ? indicatorPadding : arrowPadding
        spacing: control.spacing
        mirrored: control.mirrored
        display: control.display
        alignment: Qt.AlignLeft
        icon: control.icon
        text: control.text
        font: control.font
        color: control.palette.windowText
        opacity: control.enabled ? 1 : 0.5
    }

    arrow: ColorImage {
        x: control.mirrored ? control.padding : control.width - width - control.rightPadding
        y: control.topPadding + (control.availableHeight - height) / 2
        width: 16
        height: 16
        sourceSize: Qt.size(16, 16)
        visible: control.subMenu
        mirror: control.mirrored
        color: control.palette.windowText
        source: "qrc:/qt/qml/Nextcloud/Photos/icons/forward.svg"
    }

    indicator: Item {
        x: control.mirrored ? control.width - width - control.rightPadding : control.leftPadding
        y: control.topPadding + (control.availableHeight - height) / 2
        implicitWidth: 16
        implicitHeight: 16
        visible: control.checkable
        ColorImage {
            anchors.fill: parent
            sourceSize: Qt.size(16, 16)
            source: "qrc:/qt/qml/Nextcloud/Photos/icons/check.svg"
            color: control.palette.windowText
            visible: control.checked
        }
    }

    background: Rectangle {
        implicitWidth: 200
        implicitHeight: 34
        radius: AdwTokens.radius
        color: AdwTokens.fg(control.down ? 0.16 : (control.highlighted || control.hovered) ? 0.07 : 0)
    }
}
