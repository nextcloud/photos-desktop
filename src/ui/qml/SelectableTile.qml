// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos

/// A picture with a caption that can be selected (Recently deleted, Clean up): the selection is outlined in the accent
/// colour with a check mark, as in the photo grid.
Item {
    id: tile

    property string source
    property string title
    property string subtitle
    property string badge
    property bool selected: false
    property bool isVideo: false
    signal clicked(int modifiers)
    signal doubleClicked()

    Rectangle {
        id: frame
        anchors.left: parent.left
        anchors.right: parent.right
        height: width
        radius: Theme.radius
        color: Theme.placeholder
        clip: true

        Image {
            anchors.fill: parent
            source: tile.source
            fillMode: Image.PreserveAspectCrop
            asynchronous: true
            sourceSize: Qt.size(256, 256)
        }
        Icon {
            anchors.centerIn: parent
            visible: tile.source.length === 0
            iconId: tile.isVideo ? "video" : "photo"
            size: 32
            color: Theme.tertiaryText
        }
        Label {
            visible: tile.isVideo || tile.badge.length > 0
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.margins: 6
            text: tile.badge.length > 0 ? tile.badge : "▶"
            color: "white"
            font: Theme.smallFont
            padding: 3
            leftPadding: 6
            rightPadding: 6
            background: Rectangle { radius: height / 2; color: Qt.rgba(0, 0, 0, 0.55) }
        }
        Rectangle {
            anchors.fill: parent
            visible: tile.selected
            color: "transparent"
            radius: Theme.radius
            border.width: 3
            border.color: Theme.accent
        }
        Rectangle {
            visible: tile.selected
            anchors.top: parent.top
            anchors.right: parent.right
            anchors.margins: 6
            width: 22
            height: 22
            radius: 11
            color: Theme.accent
            Icon { anchors.centerIn: parent; iconId: "check"; size: 14; color: "white" }
        }
    }
    ColumnLayout {
        anchors.top: frame.bottom
        anchors.topMargin: 6
        anchors.left: parent.left
        anchors.right: parent.right
        spacing: 1
        Label {
            Layout.fillWidth: true
            text: tile.title
            elide: Text.ElideMiddle
        }
        Label {
            Layout.fillWidth: true
            visible: text.length > 0
            text: tile.subtitle
            color: Theme.secondaryText
            font: Theme.smallFont
            elide: Text.ElideRight
        }
    }
    MouseArea {
        anchors.fill: parent
        onClicked: mouse => tile.clicked(mouse.modifiers)
        onDoubleClicked: tile.doubleClicked()
    }
}
