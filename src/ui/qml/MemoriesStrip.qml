// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// The memories strip at the top of the Library (Apple §7.12, `timeline-memories-strip`): On this day, the year in
/// review and recent trips in one row. Hidden when there are none or when turned off in Settings › Library.
Item {
    id: strip

    /// Off: no strip, no memory computation.
    property bool active: true
    /// Folded away for now (the grid is zoomed out or scrolled): the memories stay computed.
    property bool collapsed: false
    readonly property bool hasMemories: active && memories.count > 0
    height: hasMemories && !collapsed ? column.implicitHeight + 8 : 0
    Behavior on height { NumberAnimation { duration: Motion.normal; easing.type: Motion.enterEasing } }
    visible: height > 0
    clip: true

    function scrollPage(direction) {
        const first = list.originX - list.leftMargin
        const last = list.originX + list.contentWidth + list.rightMargin - list.width
        pageScroll.to = Math.max(first, Math.min(last, list.contentX + direction * list.width * 0.8))
        pageScroll.restart()
    }

    MemoryModel {
        id: memories
        session: strip.active ? App.session : null
        limit: 12
    }

    ColumnLayout {
        id: column
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.topMargin: Theme.spacingM
        spacing: Theme.spacingS

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: Theme.margin
            Layout.rightMargin: Theme.margin
            Label {
                Layout.fillWidth: true
                text: qsTr("Memories")
                font: Theme.sectionFont
            }
            Button {
                flat: true
                text: qsTr("Show All")
                onClicked: Navigator.navigate("memories")
            }
        }

        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: 150

            ListView {
                id: list
                anchors.fill: parent
                orientation: ListView.Horizontal
                spacing: Theme.spacingL
                leftMargin: Theme.margin
                rightMargin: Theme.margin
                clip: true
                model: memories
                boundsBehavior: Flickable.StopAtBounds
                keyNavigationEnabled: true
                // The arrows page through the strip; the scroll bar only shows while the pointer is over the strip or
                // the strip moves (the styles of Windows, KDE and the Mac's "always" setting kept it there for good).
                ScrollBar.horizontal: ScrollBar {
                    id: stripBar
                    policy: ScrollBar.AsNeeded
                    opacity: stripHover.hovered || list.moving || pressed || pageScroll.running ? 1 : 0
                    visible: opacity > 0
                    Behavior on opacity { NumberAnimation { duration: Motion.fade } }
                }
                delegate: MemoryCard {
                    required property string memoryId
                    required property string title
                    required property string subtitle
                    required property var cover
                    required property string coverEtag
                    required property string fileIds
                    width: 230
                    height: list.height - 10
                    cardTitle: title
                    cardSubtitle: subtitle
                    coverFileId: cover
                    coverEtagValue: coverEtag
                    required property string kind
                    onOpened: Navigator.navigate("memory", { memoryId: memoryId, title: title, subtitle: subtitle, fileIds: fileIds,
                                                          albumName: memories.albumName(memoryId), kind: kind })
                    onPlayFilmRequested: Navigator.playFilm(memories.memory(memoryId)) // Films
                }
            }

            HoverHandler { id: stripHover }

            // More memories to the side: the cut edge fades, and a button scrolls a page (mouse users have no
            // horizontal wheel; the thin scroll bar only shows on hover).
            NumberAnimation { id: pageScroll; target: list; property: "contentX"; duration: Motion.normal; easing.type: Motion.enterEasing }
            EdgeFade { anchors.left: parent.left; shown: !list.atXBeginning; mirrored: true }
            EdgeFade { anchors.right: parent.right; shown: !list.atXEnd }
            StripArrow { anchors.left: parent.left; anchors.leftMargin: Theme.spacingS; shown: !list.atXBeginning; iconId: "back"; direction: -1; text: qsTr("Earlier Memories") }
            StripArrow { anchors.right: parent.right; anchors.rightMargin: Theme.spacingS; shown: !list.atXEnd; iconId: "forward"; direction: 1; text: qsTr("More Memories") }
        }
    }

    component EdgeFade: Rectangle {
        id: edgeFade
        property bool shown
        property bool mirrored: false
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.bottomMargin: Theme.spacingL
        width: 56
        visible: shown
        gradient: Gradient {
            orientation: Gradient.Horizontal
            GradientStop { position: 0; color: Qt.rgba(Theme.contentBackground.r, Theme.contentBackground.g, Theme.contentBackground.b, edgeFade.mirrored ? 1 : 0) }
            GradientStop { position: 1; color: Qt.rgba(Theme.contentBackground.r, Theme.contentBackground.g, Theme.contentBackground.b, edgeFade.mirrored ? 0 : 1) }
        }
    }

    component StripArrow: AbstractButton {
        id: arrow
        property bool shown
        property string iconId
        property int direction: 1
        anchors.verticalCenter: parent.verticalCenter
        anchors.verticalCenterOffset: -5
        width: 32
        height: 32
        visible: shown
        hoverEnabled: true
        focusPolicy: Qt.NoFocus // the list itself takes the arrow keys
        property string a11yKeyboardAlternative: qsTr("Left and Right arrow keys in the list of memories")
        Accessible.name: text
        ToolTip.visible: hovered
        ToolTip.text: text
        ToolTip.delay: 600
        onClicked: strip.scrollPage(direction)
        background: Rectangle {
            radius: width / 2
            color: Theme.contentBackground
            border.width: 1
            border.color: Theme.separator
            opacity: arrow.hovered ? 1 : 0.92
        }
        contentItem: Item {
            Icon { anchors.centerIn: parent; iconId: arrow.iconId; size: 16; color: Theme.text }
        }
    }
}
