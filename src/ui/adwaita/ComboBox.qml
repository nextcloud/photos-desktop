// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// linux-polish: libadwaita's drop-down: Fusion's combo box drawn as a flat tinted button with a "pan down" arrow and a
// rounded popover list.

import QtQuick
import QtQuick.Templates as T
import QtQuick.Controls.impl
import QtQuick.Controls.Fusion as Fusion

Fusion.ComboBox {
    id: control

    hoverEnabled: true
    leftPadding: 10
    rightPadding: 10 + (indicator ? indicator.width : 0)

    indicator: ColorImage {
        x: control.mirrored ? control.leftPadding : control.width - width - 10
        y: (control.height - height) / 2
        width: 16
        height: 16
        sourceSize: Qt.size(16, 16)
        rotation: -90
        color: control.palette.buttonText
        opacity: control.enabled ? 1 : 0.5
        source: "qrc:/qt/qml/Nextcloud/Photos/icons/back.svg"
    }

    // linux-pass: an editable combo box is one tinted entry (Fusion's white text field left a strip of the tint and a
    // frame inside it).
    contentItem: T.TextField {
        topPadding: 4
        bottomPadding: 4
        text: control.editable ? control.editText : control.displayText
        enabled: control.editable
        autoScroll: control.editable
        readOnly: control.down
        inputMethodHints: control.inputMethodHints
        validator: control.validator
        selectByMouse: control.selectTextByMouse
        color: control.palette.text
        selectionColor: control.palette.highlight
        selectedTextColor: control.palette.highlightedText
        verticalAlignment: Text.AlignVCenter
        font: control.font
    }

    background: Rectangle {
        implicitWidth: 120
        implicitHeight: AdwTokens.controlHeight
        radius: AdwTokens.radius
        opacity: control.enabled ? 1 : 0.5
        color: control.editable ? AdwTokens.fg(0.1)
                                : AdwTokens.fg(control.down || control.popup.visible ? 0.28 : control.hovered ? 0.15 : 0.1)
        border.width: control.visualFocus || (control.editable && control.activeFocus) ? 2 : 0
        border.color: AdwTokens.tint(AdwTokens.accent, 0.5)
    }
}
