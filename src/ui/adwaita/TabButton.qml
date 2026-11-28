// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// linux-polish: one toggle of a libadwaita toggle group: raised and bold while selected.

import QtQuick
import QtQuick.Templates as T
import QtQuick.Controls.impl

T.TabButton {
    id: control

    implicitWidth: Math.max(implicitBackgroundWidth + leftInset + rightInset,
                            implicitContentWidth + leftPadding + rightPadding)
    implicitHeight: Math.max(implicitBackgroundHeight + topInset + bottomInset,
                             implicitContentHeight + topPadding + bottomPadding)

    padding: 4
    leftPadding: 10
    rightPadding: 10
    spacing: 6
    hoverEnabled: true
    font.weight: control.checked ? Font.Bold : Font.Normal

    icon.width: 16
    icon.height: 16
    icon.color: control.palette.windowText

    contentItem: IconLabel {
        spacing: control.spacing
        mirrored: control.mirrored
        display: control.display
        icon: control.icon
        text: control.text
        font: control.font
        color: control.palette.windowText
        opacity: control.enabled ? 1 : 0.5
    }

    background: Rectangle {
        implicitHeight: 28
        radius: AdwTokens.radius
        color: control.checked ? (AdwTokens.dark ? Qt.rgba(1, 1, 1, 0.15) : "white")
                               : AdwTokens.fg(control.down ? 0.1 : control.hovered ? 0.05 : 0)
        border.width: control.checked && !AdwTokens.dark ? 1 : 0
        border.color: Qt.rgba(0, 0, 0, 0.08)
    }
}
