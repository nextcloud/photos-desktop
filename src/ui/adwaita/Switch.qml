// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// linux-polish: libadwaita's switch: a rounded track (accent when on) with a white knob.

import QtQuick
import QtQuick.Templates as T
import QtQuick.Controls.impl

T.Switch {
    id: control

    implicitWidth: Math.max(implicitBackgroundWidth + leftInset + rightInset,
                            implicitContentWidth + leftPadding + rightPadding)
    implicitHeight: Math.max(implicitBackgroundHeight + topInset + bottomInset,
                             implicitContentHeight + topPadding + bottomPadding,
                             implicitIndicatorHeight + topPadding + bottomPadding)

    padding: 4
    spacing: 8
    hoverEnabled: true

    indicator: Rectangle {
        implicitWidth: 46
        implicitHeight: 26
        x: control.text ? (control.mirrored ? control.width - width - control.rightPadding : control.leftPadding)
                        : control.leftPadding + (control.availableWidth - width) / 2
        y: control.topPadding + (control.availableHeight - height) / 2
        radius: height / 2
        opacity: control.enabled ? 1 : 0.5
        color: control.checked ? (control.hovered ? Qt.lighter(AdwTokens.accent, 1.08) : AdwTokens.accent)
                               : AdwTokens.fg(control.down ? 0.3 : control.hovered ? 0.2 : 0.15)
        border.width: control.visualFocus ? 2 : 0
        border.color: AdwTokens.tint(AdwTokens.accent, 0.5)
        Behavior on color { ColorAnimation { duration: AdwTokens.fading(120) } }

        Rectangle {
            width: 20
            height: 20
            radius: 10
            y: 3
            x: Math.max(3, Math.min(parent.width - width - 3,
                                    control.visualPosition * (parent.width - width - 6) + 3))
            color: "white"
            border.width: 1
            border.color: Qt.rgba(0, 0, 0, 0.12)
            Behavior on x {
                enabled: !control.down
                NumberAnimation { duration: AdwTokens.moving(120); easing.type: Easing.OutCubic }
            }
        }
    }

    contentItem: CheckLabel {
        leftPadding: control.indicator && !control.mirrored ? control.indicator.width + control.spacing : 0
        rightPadding: control.indicator && control.mirrored ? control.indicator.width + control.spacing : 0
        text: control.text
        font: control.font
        color: control.palette.windowText
        opacity: control.enabled ? 1 : 0.5
    }
}
