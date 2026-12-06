// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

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
    /// delight-a: the album whose key photos the living cover shows (empty: a still cover).
    property string livingAlbumId
    signal opened()

    hoverEnabled: true
    padding: 0
    // d8-quality: a Tab stop (ItemDelegate takes no focus by default) with a name for screen readers.
    focusPolicy: Qt.StrongFocus
    Accessible.name: cardSubtitle.length > 0 ? cardTitle + ", " + cardSubtitle : cardTitle
    // A single click opens cards on every platform (they are links, not selectable files).
    onClicked: opened()
    Keys.onReturnPressed: opened()
    Keys.onEnterPressed: opened()

    background: Item {}

    contentItem: ColumnLayout {
        spacing: Theme.spacingS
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
            // delight-a: a living cover (Apple §16.8) that cross-fades between a few key photos of the album.
            AmbientCover {
                anchors.fill: parent
                coverFileId: card.coverFileId
                coverEtag: card.coverEtagValue
                albumId: card.livingAlbumId
                // d8-quality: the picture grows a little inside its frame under the pointer (Apple §17.7); not with Reduce Motion.
                scale: card.hovered && Motion.moves ? 1.04 : 1
                Behavior on scale { NumberAnimation { duration: Motion.normal; easing.type: Motion.enterEasing } }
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
                anchors.margins: Theme.spacingS
                width: 24
                height: 24
                radius: height / 2
                color: Theme.scrimSoft
                Icon {
                    anchors.centerIn: parent
                    iconId: "available-offline"
                    size: 16
                    color: Theme.overlayText
                }
                Accessible.name: qsTr("Available offline")
            }
        }
        Rectangle {
            id: coverMask
            visible: false // so not laid out: its size is its own
            width: card.width // qmllint disable Quick.layout-positioning
            height: card.width // qmllint disable Quick.layout-positioning
            radius: Theme.cardRadius
            layer.enabled: true
        }
        Label {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            text: card.cardTitle
            font.weight: Font.DemiBold
            elide: Text.ElideRight
        }
        Label {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            text: card.cardSubtitle
            color: Theme.secondaryText
            font: Theme.smallFont
            elide: Text.ElideRight
        }
    }
}
