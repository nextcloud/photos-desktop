// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Effects
import Nextcloud.Photos

/// An album (or place) as a card: cover, title, count.
ItemDelegate {
    id: card

    property string cardTitle
    property string cardSubtitle
    property var coverFileId: 0
    property string coverEtagValue
    property string placeholderIcon: "album"
    /// share-offline: kept on this computer (SPEC §7.19).
    property bool offline: false
    signal opened()

    hoverEnabled: true
    padding: 0
    // A single click opens cards on every platform (they are links, not selectable files).
    onClicked: opened()
    Keys.onReturnPressed: opened()
    Keys.onEnterPressed: opened()

    background: Item {}

    contentItem: ColumnLayout {
        spacing: 6
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: width
            radius: Theme.cardRadius
            color: Theme.placeholder
            // Rounded corners for the cover, as the platforms' own photo apps draw album cards.
            // (Not with the software renderer, which has no shader effects: square covers there.)
            layer.enabled: GraphicsInfo.api !== GraphicsInfo.Software
            layer.effect: MultiEffect {
                maskEnabled: true
                maskSource: coverMask
                maskThresholdMin: 0.5
                maskSpreadAtMin: 1
            }
            Image {
                anchors.fill: parent
                visible: card.coverFileId > 0
                source: card.coverFileId > 0 ? "image://photos/" + card.coverFileId + "/256?etag=" + encodeURIComponent(card.coverEtagValue) : ""
                fillMode: Image.PreserveAspectCrop
                asynchronous: true
                sourceSize: Qt.size(256, 256)
                opacity: status === Image.Ready ? 1 : 0
                Behavior on opacity { NumberAnimation { duration: 180 } }
            }
            Icon {
                anchors.centerIn: parent
                visible: !(card.coverFileId > 0)
                iconId: card.placeholderIcon
                size: 40
                color: Theme.tertiaryText
            }
            Rectangle {
                anchors.fill: parent
                radius: parent.radius
                color: "transparent"
                border.width: card.visualFocus ? 2 : 0
                border.color: Theme.accent
            }
            Rectangle {
                anchors.fill: parent
                color: card.hovered ? Qt.rgba(0, 0, 0, 0.06) : "transparent"
            }
            // share-offline: offline badge.
            Rectangle {
                visible: card.offline
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.margins: 6
                width: 24
                height: 24
                radius: 12
                color: Qt.rgba(0, 0, 0, 0.45)
                Icon {
                    anchors.centerIn: parent
                    iconId: "available-offline"
                    size: 16
                    color: "white"
                }
                Accessible.name: qsTr("Available offline")
            }
        }
        Rectangle {
            id: coverMask
            visible: false
            width: card.width
            height: card.width
            radius: Theme.cardRadius
            layer.enabled: true
        }
        Label {
            Layout.fillWidth: true
            text: card.cardTitle
            font.weight: Font.DemiBold
            elide: Text.ElideRight
        }
        Label {
            Layout.fillWidth: true
            text: card.cardSubtitle
            color: Theme.secondaryText
            font: Theme.smallFont
            elide: Text.ElideRight
        }
    }
}
