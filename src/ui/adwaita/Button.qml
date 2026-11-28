// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// linux-polish: libadwaita's button: no border, a light tint of the text colour, 6 px corners, bold label. A
// highlighted button is the suggested action: accent colour and a pill shape.

import QtQuick
import QtQuick.Templates as T
import QtQuick.Controls.impl

T.Button {
    id: control

    implicitWidth: Math.max(implicitBackgroundWidth + leftInset + rightInset,
                            implicitContentWidth + leftPadding + rightPadding)
    implicitHeight: Math.max(implicitBackgroundHeight + topInset + bottomInset,
                             implicitContentHeight + topPadding + bottomPadding)

    readonly property bool hasText: text.length > 0 && display !== T.AbstractButton.IconOnly
    padding: 6
    leftPadding: highlighted ? 20 : hasText ? 14 : 9
    rightPadding: leftPadding
    spacing: 6
    hoverEnabled: true
    font.weight: hasText ? Font.Bold : Font.Normal

    icon.width: 16
    icon.height: 16
    icon.color: highlighted ? "white" : control.palette.buttonText

    contentItem: IconLabel {
        spacing: control.spacing
        mirrored: control.mirrored
        display: control.display
        icon: control.icon
        text: control.text
        font: control.font
        color: control.highlighted ? "white" : control.palette.buttonText
        opacity: control.enabled ? 1 : 0.5
    }

    background: Rectangle {
        implicitWidth: control.highlighted ? 96 : 34
        implicitHeight: AdwTokens.controlHeight
        radius: control.highlighted ? height / 2 : AdwTokens.radius
        visible: !control.flat || control.down || control.checked || control.hovered || control.highlighted
        opacity: control.enabled ? 1 : 0.5
        color: control.highlighted
               ? (control.down ? AdwTokens.accentPressed : control.hovered ? Qt.lighter(AdwTokens.accent, 1.08) : AdwTokens.accent)
               : control.flat
                 ? AdwTokens.fg(control.down ? 0.16 : control.checked ? 0.1 : control.hovered ? 0.07 : 0)
                 : AdwTokens.fg(control.down ? 0.28 : control.checked ? (control.hovered ? 0.35 : 0.3) : control.hovered ? 0.15 : 0.1)
        border.width: control.visualFocus ? 2 : 0
        border.color: AdwTokens.tint(AdwTokens.accent, 0.5)
    }
}
