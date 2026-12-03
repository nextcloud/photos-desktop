// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// Utilities › Insights (Apple §16.5.1): what the library's EXIF says about how its photos were taken. Cards with bar
/// charts; every bar opens its photos. The camera data is read from the server in the background meanwhile.
Page {
    id: page
    readonly property var grid: null

    function automation(command) {
        const parts = command.split(" ")
        if (parts[0] === "state")
            return JSON.stringify({ reading: insights.reading, read: insights.read, total: insights.total, analysed: insights.analysed,
                                    withCameraData: insights.withCameraData, cameras: insights.cameras.length,
                                    lenses: insights.lenses.length, focal: insights.focalLengths.length, reviewed: insights.reviewed })
        if (parts[0] === "open") {
            // "open <chart> <index>": what a click on that bar does.
            const list = insights[parts[1]] || []
            const bar = list[parseInt(parts[2]) || 0]
            if (!bar)
                return "no bar"
            insights.openPhotos(bar.filter, bar.label)
            return bar.filter
        }
        return "unknown"
    }

    background: Rectangle { color: Theme.contentBackground }

    InsightsModel {
        id: insights
        session: App.session
        onPhotosReady: (title, key, count) => {
            if (page.StackView.view)
                page.StackView.view.push(photosPage, { title: title, key: key })
        }
    }

    Component {
        id: photosPage
        CollectionPage {
            source: "ids"
            emptyText: qsTr("No photos")
        }
    }

    header: PageHeader {
        title: qsTr("Insights")
        subtitle: insights.reading || (insights.total > 0 && insights.read < insights.total)
                  ? qsTr("Reading camera data: %1 of %2 photos").arg(insights.read).arg(insights.total)
                  : insights.loaded ? qsTr("%n photo(s) with camera data", "", insights.withCameraData) : ""
        HeaderButton {
            text: qsTr("Refresh")
            iconId: "refresh"
            onClicked: insights.reload()
        }
    }

    ScrollView {
        id: scroll
        anchors.fill: parent
        contentWidth: availableWidth

        ColumnLayout {
            width: scroll.availableWidth
            spacing: 18

            Item { implicitHeight: 4 }

            ColumnLayout {
                visible: insights.loaded && insights.withCameraData === 0
                Layout.fillWidth: true
                Layout.topMargin: 60
                spacing: 10
                Icon { Layout.alignment: Qt.AlignHCenter; iconId: "insights"; size: 56; color: Theme.tertiaryText }
                Label {
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                    text: insights.reading ? qsTr("Reading camera data…") : qsTr("No camera data yet")
                    font: Theme.titleFont
                }
                Label {
                    Layout.fillWidth: true
                    Layout.leftMargin: 40
                    Layout.rightMargin: 40
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    color: Theme.secondaryText
                    text: qsTr("Your Nextcloud reads the camera data of JPEG, TIFF and WebP photos. Insights shows which cameras, lenses and settings you use.")
                }
            }

            Card {
                title: qsTr("Cameras")
                visible: insights.cameras.length > 0
                InsightsChart { bars: insights.cameras; onBarClicked: (filter, label) => insights.openPhotos(filter, label) }
            }
            Card {
                title: qsTr("Lenses")
                visible: insights.lenses.length > 0
                InsightsChart { bars: insights.lenses; onBarClicked: (filter, label) => insights.openPhotos(filter, label) }
            }
            Card {
                title: qsTr("Focal Lengths")
                footnote: qsTr("The 35 mm equivalent where the camera wrote one.")
                visible: insights.focalLengths.length > 0
                InsightsChart { kind: "columns"; bars: insights.focalLengths; onBarClicked: (filter, label) => insights.openPhotos(filter, label) }
            }
            Card {
                title: qsTr("Apertures")
                visible: insights.apertures.length > 0
                InsightsChart { kind: "columns"; bars: insights.apertures; onBarClicked: (filter, label) => insights.openPhotos(filter, label) }
            }
            Card {
                title: qsTr("ISO")
                visible: insights.isos.length > 0
                InsightsChart { kind: "columns"; bars: insights.isos; onBarClicked: (filter, label) => insights.openPhotos(filter, label) }
            }
            Card {
                title: qsTr("Shutter Speeds")
                visible: insights.shutterSpeeds.length > 0
                InsightsChart { kind: "columns"; bars: insights.shutterSpeeds; onBarClicked: (filter, label) => insights.openPhotos(filter, label) }
            }
            Card {
                title: qsTr("Time of Day")
                footnote: qsTr("By the camera's clock.")
                visible: insights.withCameraData > 0
                InsightsChart { kind: "columns"; bars: insights.hours; onBarClicked: (filter, label) => insights.openPhotos(filter, qsTr("%1:00").arg(label)) }
            }
            Card {
                title: qsTr("Keeper Rate by Lens")
                footnote: insights.keeperRates.length > 0 ? qsTr("Keepers are picked photos and photos with 3 stars or more that are not rejected.")
                                                          : ""
                visible: insights.withCameraData > 0
                InsightsChart {
                    kind: "rates"
                    visible: insights.keeperRates.length > 0
                    bars: insights.keeperRates
                    onBarClicked: (filter, label) => insights.openPhotos(filter, label)
                }
                Label {
                    visible: insights.keeperRates.length === 0
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: Theme.secondaryText
                    text: qsTr("Rate your photos with the keys 1–5 and pick the best with P: this card then shows how many keepers each lens gives you.")
                }
            }

            Label {
                Layout.fillWidth: true
                Layout.leftMargin: Theme.margin
                Layout.rightMargin: Theme.margin
                Layout.bottomMargin: 16
                wrapMode: Text.Wrap
                color: Theme.tertiaryText
                font: Theme.smallFont
                text: qsTr("Worked out on this computer from the camera data your Nextcloud keeps. Nothing is sent anywhere.")
            }
        }
    }

    component Card: Rectangle {
        id: card
        property string title
        property string footnote
        default property alias content: body.data
        Layout.fillWidth: true
        Layout.leftMargin: Theme.margin
        Layout.rightMargin: Theme.margin
        implicitHeight: column.implicitHeight + 28
        radius: Theme.cardRadius
        color: Theme.isWindows ? (Theme.dark ? "#2d2d2d" : "#ffffff") : Theme.placeholder
        border.color: Theme.separator
        children: ColumnLayout {
            id: column
            anchors.fill: parent
            anchors.margins: 14
            spacing: 10
            Label { textFormat: Text.PlainText; Layout.fillWidth: true; text: card.title; font: Theme.sectionFont }
            ColumnLayout {
                id: body
                Layout.fillWidth: true
                spacing: 8
            }
            Label {
                textFormat: Text.PlainText
                visible: card.footnote.length > 0
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: card.footnote
                color: Theme.tertiaryText
                font: Theme.smallFont
            }
        }
    }
}
