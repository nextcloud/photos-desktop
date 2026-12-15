// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos

/// A search filter chip (Apple SR-2, §16.2): icon and label; with a remove button when it is an applied filter, a quiet
/// kind label when it is a suggestion.
AbstractButton {
    id: chip

    property string iconId: "search"
    property string kindLabel
    property bool removable: false
    property bool applied: removable
    signal removeClicked()

    hoverEnabled: true
    focusPolicy: Qt.TabFocus
    implicitHeight: Theme.isWindows ? 30 : 28
    implicitWidth: row.implicitWidth + 2 * 10
    Accessible.name: kindLabel.length > 0 ? text + ", " + kindLabel : text

    background: Rectangle {
        radius: height / 2
        color: chip.applied ? Qt.rgba(Theme.accent.r, Theme.accent.g, Theme.accent.b, chip.hovered ? 0.24 : 0.16)
                            : (chip.hovered ? Qt.rgba(Theme.text.r, Theme.text.g, Theme.text.b, 0.12) : Theme.placeholder)
        border.width: chip.visualFocus ? 2 : 0
        border.color: Theme.accent
    }

    contentItem: Item {
        RowLayout {
            id: row
            anchors.centerIn: parent
            spacing: Theme.spacingS
            Icon {
                iconId: chip.iconId
                size: 14
                color: chip.applied ? Theme.accent : Theme.secondaryText
            }
            Label {
                textFormat: Text.PlainText
                text: chip.text
                font.weight: chip.applied ? Font.DemiBold : Font.Normal
            }
            Label {
                textFormat: Text.PlainText
                visible: chip.kindLabel.length > 0 && !chip.removable
                text: chip.kindLabel
                color: Theme.tertiaryText
                font: Theme.smallFont
            }
            Item {
                visible: chip.removable
                implicitWidth: 16
                implicitHeight: 16
                Icon {
                    anchors.centerIn: parent
                    iconId: "close"
                    size: 12
                    color: Theme.secondaryText
                }
                MouseArea {
                    anchors.fill: parent
                    anchors.margins: -4
                    cursorShape: Qt.PointingHandCursor
                    onClicked: chip.removeClicked()
                }
                Accessible.role: Accessible.Button
                Accessible.name: qsTr("Remove %1").arg(chip.text)
            }
        }
    }
    Keys.onPressed: event => {
        if (removable && (event.key === Qt.Key_Delete || event.key === Qt.Key_Backspace)) {
            removeClicked()
            event.accepted = true
        }
    }
}
