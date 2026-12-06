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
    property bool showsVideo: false
    signal clicked(int modifiers)
    signal doubleClicked()

    // d8-quality: a selectable list item for screen readers and the keyboard: Tab reaches it, Space selects (Ctrl+Space
    // adds to the selection), Return opens; a focus ring shows where the keyboard is.
    activeFocusOnTab: true
    Accessible.role: Accessible.CheckBox
    Accessible.name: subtitle.length > 0 ? title + ", " + subtitle : title
    Accessible.checkable: true
    Accessible.checked: selected
    Accessible.onPressAction: tile.clicked(Qt.ControlModifier)
    Accessible.onToggleAction: tile.clicked(Qt.ControlModifier)
    Keys.onSpacePressed: event => tile.clicked(event.modifiers & Qt.ControlModifier ? Qt.ControlModifier : 0)
    Keys.onReturnPressed: tile.doubleClicked()
    Keys.onEnterPressed: tile.doubleClicked()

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
            iconId: tile.showsVideo ? "video" : "photo"
            size: 32
            color: Theme.tertiaryText
        }
        Label {
            textFormat: Text.PlainText
            visible: tile.showsVideo || tile.badge.length > 0
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.margins: Theme.spacingS
            text: tile.badge.length > 0 ? tile.badge : "▶"
            color: Theme.overlayText
            font: Theme.smallFont
            padding: 3
            leftPadding: Theme.spacingS
            rightPadding: Theme.spacingS
            background: Rectangle { radius: height / 2; color: Theme.badgeBackground }
        }
        Rectangle {
            anchors.fill: parent
            visible: tile.activeFocus && !tile.selected // d8-quality: keyboard focus
            color: "transparent"
            radius: Theme.radius
            border.width: 2
            border.color: Theme.accent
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
            anchors.margins: Theme.spacingS
            width: 22
            height: 22
            radius: height / 2
            color: Theme.accentFill // d8-quality: contrast of the tick
            Icon { anchors.centerIn: parent; iconId: "check"; size: 14; color: Theme.textOnAccent }
        }
    }
    ColumnLayout {
        anchors.top: frame.bottom
        anchors.topMargin: Theme.spacingS
        anchors.left: parent.left
        anchors.right: parent.right
        spacing: 1
        Label {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            text: tile.title
            elide: Text.ElideMiddle
        }
        Label {
            textFormat: Text.PlainText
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
        onClicked: mouse => { tile.forceActiveFocus(Qt.MouseFocusReason); tile.clicked(mouse.modifiers) }
        onDoubleClicked: tile.doubleClicked()
    }
}
