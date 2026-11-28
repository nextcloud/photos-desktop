// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// linux-polish: a flat header-bar button of libadwaita (34 px, 6 px corners, a faint tint on hover).

import QtQuick
import QtQuick.Templates as T
import QtQuick.Controls.impl

T.ToolButton {
    id: control

    implicitWidth: Math.max(implicitBackgroundWidth + leftInset + rightInset,
                            implicitContentWidth + leftPadding + rightPadding)
    implicitHeight: Math.max(implicitBackgroundHeight + topInset + bottomInset,
                             implicitContentHeight + topPadding + bottomPadding)

    readonly property bool hasText: text.length > 0 && display !== T.AbstractButton.IconOnly
    padding: 6
    leftPadding: hasText ? 12 : 9
    rightPadding: leftPadding
    spacing: 6
    hoverEnabled: true
    flat: true
    font.weight: hasText ? Font.Bold : Font.Normal

    icon.width: 16
    icon.height: 16
    icon.color: control.palette.buttonText

    contentItem: IconLabel {
        spacing: control.spacing
        mirrored: control.mirrored
        display: control.display
        icon: control.icon
        text: control.text
        font: control.font
        color: control.palette.buttonText
        opacity: control.enabled ? 1 : 0.5
    }

    background: Rectangle {
        implicitWidth: 34
        implicitHeight: AdwTokens.controlHeight
        radius: AdwTokens.radius
        color: AdwTokens.fg(control.down ? 0.16 : (control.checked || control.highlighted) ? (control.hovered ? 0.15 : 0.12)
                            : control.hovered ? 0.07 : 0)
        border.width: control.visualFocus ? 2 : 0
        border.color: AdwTokens.tint(AdwTokens.accent, 0.5)
    }
}
