// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// Memories (Apple §7.12): On this day, the year in review and trips, as cards.
Page {
    id: page
    readonly property var grid: null
    readonly property alias memoryModel: memories

    background: Rectangle { color: Theme.contentBackground }

    MemoryModel {
        id: memories
        session: App.session
    }

    function open(row) {
        Navigator.navigate("memory", { memoryId: row.memoryId, title: row.title, subtitle: row.subtitle, fileIds: row.fileIds,
                                    albumName: memories.albumName(row.memoryId), kind: row.kind })
    }

    header: PageHeader {
        title: qsTr("Memories")
        subtitle: memories.loaded ? qsTr("%n memory(s)", "", memories.count) : ""
        HeaderButton {
            text: qsTr("Refresh")
            iconId: "refresh"
            onClicked: memories.reload()
        }
    }

    Flickable {
        id: flick
        anchors.fill: parent
        contentHeight: content.implicitHeight + 2 * Theme.margin
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {}

        ColumnLayout {
            id: content
            x: Theme.margin
            y: Theme.margin
            width: flick.width - 2 * Theme.margin
            spacing: Theme.spacingXl

            // delight-a: the photo of the day (SPEC-2026-11-27 §7.1 row §15.8.4).
            PhotoOfDayCard {
                id: photoOfDay
                Layout.fillWidth: true
                cardWidth: Math.min(content.width, 340)
            }

            // Films: year in review and through the years (Apple §15.1 MF-3, §16.6 FS-1).
            FilmMemoriesRows {
                Layout.fillWidth: true
            }

            Repeater {
                model: [
                    { kind: "onthisday", title: qsTr("On This Day"), wide: true },
                    { kind: "recap", title: qsTr("Year Recap"), wide: true },
                    { kind: "trip", title: qsTr("Trips"), wide: false }
                ]
                delegate: ColumnLayout {
                    id: section
                    required property var modelData
                    Layout.fillWidth: true
                    spacing: Theme.spacingM
                    visible: memories.count >= 0 && memories.countOf(modelData.kind) > 0
                    Label {
                        textFormat: Text.PlainText
                        text: section.modelData.title
                        font: Theme.sectionFont
                    }
                    Flow {
                        id: flow
                        Layout.fillWidth: true
                        spacing: Theme.spacingXl
                        readonly property int columns: Math.max(1, Math.floor((width + spacing) / (section.modelData.wide ? 340 : 250)))
                        readonly property real cardWidth: Math.floor((width - (columns - 1) * spacing) / columns)
                        Repeater {
                            model: memories
                            delegate: MemoryCard {
                                required property int index
                                required property string kind
                                required property string title
                                required property string subtitle
                                required property var cover
                                required property string coverEtag
                                required property int itemCount
                                visible: kind === section.modelData.kind
                                width: flow.cardWidth
                                height: Math.round(width * (section.modelData.wide ? 0.56 : 0.75))
                                cardTitle: title
                                cardSubtitle: [subtitle, qsTr("%n item(s)", "", itemCount)].filter(s => s.length > 0).join(" · ")
                                coverFileId: cover
                                coverEtagValue: coverEtag
                                onOpened: page.open(memories.get(index))
                                onPlayFilmRequested: Navigator.playFilm(memories.get(index)) // Films
                            }
                        }
                    }
                }
            }
        }
    }

    ColumnLayout {
        anchors.centerIn: parent
        visible: memories.loaded && memories.count === 0 && !photoOfDay.visible
        width: Math.min(parent.width - 48, 420)
        spacing: Theme.spacingL
        Icon {
            Layout.alignment: Qt.AlignHCenter
            iconId: "memories"
            size: 56
            color: Theme.tertiaryText
        }
        Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            text: qsTr("No memories yet")
            font: Theme.titleFont
        }
        Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            color: Theme.secondaryText
            text: qsTr("Photos from this day in past years, your trips and the year in review show up here.")
        }
    }
}
