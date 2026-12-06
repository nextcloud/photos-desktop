// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls

/// A line of text that is a button (the sidebar's status lines): it looks like the label it stands for, and is a
/// button for the pointer, the keyboard (a Tab stop with a focus ring; Space, Return and Enter) and screen readers.
AbstractButton {
    id: control

    property color color: Theme.secondaryText
    property int elide: Text.ElideRight

    font: Theme.smallFont
    padding: 0
    hoverEnabled: true
    focusPolicy: Qt.TabFocus
    Accessible.role: Accessible.Button
    Accessible.name: text
    Keys.onReturnPressed: clicked()
    Keys.onEnterPressed: clicked()
    HoverHandler { cursorShape: Qt.PointingHandCursor }

    contentItem: Label {
        textFormat: Text.PlainText
        text: control.text
        color: control.color
        font: control.font
        elide: control.elide
    }
    background: Rectangle {
        // The focus ring, a little outside the text.
        anchors.fill: parent
        anchors.margins: -3
        radius: Theme.radius
        color: "transparent"
        border.width: control.visualFocus ? 2 : 0
        border.color: Theme.accent
    }
}
