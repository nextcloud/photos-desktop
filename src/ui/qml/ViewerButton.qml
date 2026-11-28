// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls

/// A round button over the photo: white icon on a translucent dark disc.
AbstractButton {
    id: button
    property string iconId
    property bool large: false

    implicitWidth: large ? 48 : 38
    implicitHeight: implicitWidth
    hoverEnabled: true
    focusPolicy: Qt.NoFocus
    Accessible.name: text

    background: Rectangle {
        radius: width / 2
        color: button.checked ? Qt.rgba(1, 1, 1, 0.28)
               : button.down ? Qt.rgba(1, 1, 1, 0.24)
               : button.hovered ? Qt.rgba(1, 1, 1, 0.16)
               : (button.large ? Qt.rgba(0, 0, 0, 0.35) : "transparent")
        Behavior on color { ColorAnimation { duration: 100 } }
    }
    contentItem: Item {
        Icon {
            anchors.centerIn: parent
            iconId: button.iconId
            size: button.large ? 22 : 18
            color: "white"
        }
    }

    ToolTip.visible: hovered && text.length > 0
    ToolTip.delay: 600
    ToolTip.text: text
}
