// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Effects
import Nextcloud.Photos

/// A memory as a card (Apple §7.12): the cover filling the card, the title and dates on a soft shade at the bottom.
ItemDelegate {
    id: card

    property string cardTitle
    property string cardSubtitle
    property var coverFileId: 0
    property string coverEtagValue
    signal opened()
    // Films: "Play Film" in the card's context menu (Apple §15.1).
    signal playFilmRequested()

    hoverEnabled: true
    padding: 0
    onClicked: opened()
    focusPolicy: Qt.StrongFocus // d8-quality: a Tab stop
    Keys.onReturnPressed: opened()
    Keys.onEnterPressed: opened()
    Accessible.name: cardSubtitle.length > 0 ? cardTitle + ", " + cardSubtitle : cardTitle

    background: Item {}

    // Films: the card's context menu.
    TapHandler {
        acceptedButtons: Qt.RightButton
        onTapped: cardMenu.popup()
    }
    Menu {
        id: cardMenu
        MenuItem {
            //: Menu entry, verb: open this memory
            text: qsTr("Open")
            onTriggered: card.opened()
        }
        MenuItem {
            text: qsTr("Play Film")
            onTriggered: card.playFilmRequested()
        }
    }

    contentItem: Item {
        Rectangle {
            id: frame
            anchors.fill: parent
            radius: Theme.cardRadius
            color: Theme.placeholder
            layer.enabled: GraphicsInfo.api !== GraphicsInfo.Software
            layer.effect: MultiEffect {
                maskEnabled: true
                maskSource: mask
                maskThresholdMin: 0.5
                maskSpreadAtMin: 1
            }
            Image {
                anchors.fill: parent
                visible: card.coverFileId > 0
                source: card.coverFileId > 0 ? "image://photos/" + card.coverFileId + "/1024?etag=" + encodeURIComponent(card.coverEtagValue) : ""
                fillMode: Image.PreserveAspectCrop
                asynchronous: true
                sourceSize: Qt.size(Math.max(256, card.width * 2), Math.max(256, card.height * 2))
                opacity: status === Image.Ready ? 1 : 0
                scale: card.hovered && Motion.moves ? 1.03 : 1 // d8-quality: Reduce Motion, platform curves
                Behavior on opacity { NumberAnimation { duration: Motion.fade } }
                Behavior on scale { NumberAnimation { duration: Motion.normal; easing.type: Motion.enterEasing } }
            }
            Rectangle {
                id: shade
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: parent.height * 0.6
                // Where the text begins, as a position in this gradient. From there down the shade is dark enough
                // for the white text (4.5:1 or more) whatever is under it: a white photo, or no cover at all (the
                // light placeholder while the cover loads, or a memory without one).
                readonly property real textTop: Math.max(0.05, Math.min(0.9, 1 - (caption.height + caption.anchors.margins + 6) / Math.max(1, height)))
                gradient: Gradient {
                    GradientStop { position: 0; color: "transparent" }
                    GradientStop { position: shade.textTop; color: Theme.scrim }
                    GradientStop { position: 1; color: Qt.rgba(0, 0, 0, 0.8) }
                }
            }
            Column {
                id: caption
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.margins: Theme.spacingXl
                spacing: 2
                Label {
                    textFormat: Text.PlainText
                    width: parent.width
                    text: card.cardTitle
                    color: Theme.overlayText
                    font.pixelSize: Math.round(Application.font.pixelSize * 1.25)
                    font.weight: Font.Bold
                    elide: Text.ElideRight
                }
                Label {
                    textFormat: Text.PlainText
                    width: parent.width
                    visible: text.length > 0
                    text: card.cardSubtitle
                    color: Qt.rgba(1, 1, 1, 0.92) // d8-quality: contrast over photos
                    font: Theme.smallFont
                    elide: Text.ElideRight
                }
            }
            Rectangle {
                anchors.fill: parent
                radius: parent.radius
                color: "transparent"
                border.width: card.visualFocus ? 2 : 0
                border.color: Theme.accent
            }
        }
        Rectangle {
            id: mask
            visible: false
            width: frame.width
            height: frame.height
            radius: Theme.cardRadius
            layer.enabled: true
        }
    }
}
