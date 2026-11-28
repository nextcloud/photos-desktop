// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// linux-polish: libadwaita's entry: a tinted rounded field without a border; the accent outlines it while focused.

import QtQuick
import QtQuick.Templates as T
import QtQuick.Controls.impl

T.TextField {
    id: control

    implicitWidth: implicitBackgroundWidth + leftInset + rightInset
                   || Math.max(contentWidth, placeholder.implicitWidth) + leftPadding + rightPadding
    implicitHeight: Math.max(implicitBackgroundHeight + topInset + bottomInset,
                             contentHeight + topPadding + bottomPadding,
                             placeholder.implicitHeight + topPadding + bottomPadding)

    padding: 6
    leftPadding: 9
    rightPadding: 9
    hoverEnabled: true

    color: control.palette.text
    selectionColor: AdwTokens.tint(AdwTokens.accent, 0.35)
    selectedTextColor: control.palette.text
    placeholderTextColor: control.palette.placeholderText
    verticalAlignment: TextInput.AlignVCenter

    PlaceholderText {
        id: placeholder
        x: control.leftPadding
        y: control.topPadding
        width: control.width - (control.leftPadding + control.rightPadding)
        height: control.height - (control.topPadding + control.bottomPadding)
        text: control.placeholderText
        font: control.font
        color: control.placeholderTextColor
        verticalAlignment: control.verticalAlignment
        visible: !control.length && !control.preeditText && (!control.activeFocus || control.horizontalAlignment !== Qt.AlignHCenter)
        elide: Text.ElideRight
        renderType: control.renderType
    }

    background: Rectangle {
        implicitWidth: 160
        implicitHeight: AdwTokens.controlHeight
        radius: AdwTokens.radius
        opacity: control.enabled ? 1 : 0.5
        color: AdwTokens.fg(control.hovered && !control.activeFocus ? 0.13 : 0.1)
        border.width: control.activeFocus ? 2 : 0
        border.color: AdwTokens.tint(AdwTokens.accent, 0.5)
    }
}
