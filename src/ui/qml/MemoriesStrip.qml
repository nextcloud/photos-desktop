// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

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
    readonly property bool hasMemories: active && memories.count > 0
    height: hasMemories ? column.implicitHeight + 8 : 0
    visible: hasMemories
    clip: true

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
        anchors.topMargin: 8
        spacing: 6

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
                onClicked: window.navigate("memories")
            }
        }

        ListView {
            id: list
            Layout.fillWidth: true
            Layout.preferredHeight: 150
            orientation: ListView.Horizontal
            spacing: 10
            leftMargin: Theme.margin
            rightMargin: Theme.margin
            clip: true
            model: memories
            boundsBehavior: Flickable.StopAtBounds
            keyNavigationEnabled: true
            ScrollBar.horizontal: ScrollBar { policy: ScrollBar.AsNeeded }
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
                onOpened: window.navigate("memory", { memoryId: memoryId, title: title, subtitle: subtitle, fileIds: fileIds,
                                                      albumName: memories.albumName(memoryId), kind: kind })
                onPlayFilmRequested: window.playFilm(memories.memory(memoryId)) // Films
            }
        }
    }
}
