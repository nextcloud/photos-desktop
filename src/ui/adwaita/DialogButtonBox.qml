// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// linux-polish: the responses of a libadwaita dialog: pill buttons, Cancel first and the accepting action last and
// highlighted (GNOME's order on every GTK desktop).

import QtQuick
import QtQuick.Templates as T
import QtQuick.Controls.impl

T.DialogButtonBox {
    id: control

    implicitWidth: Math.max(implicitBackgroundWidth + leftInset + rightInset,
                            implicitContentWidth + leftPadding + rightPadding)
    implicitHeight: Math.max(implicitBackgroundHeight + topInset + bottomInset,
                             implicitContentHeight + topPadding + bottomPadding)

    spacing: 12
    padding: 24
    topPadding: 12
    alignment: Qt.AlignRight
    buttonLayout: T.DialogButtonBox.GnomeLayout

    delegate: Button {
        id: response
        readonly property int role: T.DialogButtonBox.buttonRole
        highlighted: role === T.DialogButtonBox.AcceptRole || role === T.DialogButtonBox.YesRole
        background: Rectangle {
            implicitWidth: 96
            implicitHeight: AdwTokens.controlHeight
            radius: height / 2
            opacity: response.enabled ? 1 : 0.5
            color: response.highlighted
                   ? (response.down ? AdwTokens.accentPressed : response.hovered ? Qt.lighter(AdwTokens.accent, 1.08) : AdwTokens.accent)
                   : AdwTokens.fg(response.down ? 0.28 : response.hovered ? 0.15 : 0.1)
            border.width: response.visualFocus ? 2 : 0
            border.color: AdwTokens.tint(AdwTokens.accent, 0.5)
        }
    }

    contentItem: ListView {
        implicitWidth: contentWidth
        model: control.contentModel
        spacing: control.spacing
        orientation: ListView.Horizontal
        boundsBehavior: Flickable.StopAtBounds
        snapMode: ListView.SnapToItem
    }

    background: Item {
        implicitHeight: AdwTokens.controlHeight
    }
}
