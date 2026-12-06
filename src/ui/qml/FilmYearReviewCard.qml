// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import Nextcloud.Photos

/// One story-shaped card of the year in review (Apple §15.1 MF-3), designed at 360 × 640 and scaled to fit. Numbers
/// count up when the card comes into view (not with Reduce Motion).
Item {
    id: card

    property var cardData: ({})
    property bool current: false
    property bool reduceMotion: false
    property string serifFamily: "serif"

    implicitWidth: 360
    implicitHeight: 640

    readonly property color tint: {
        switch (card.cardData.kind) {
        case "intro": return "#1d3557"
        case "busiestDay": return "#6a2c70"
        case "topMonth": return "#0b6e4f"
        case "streak": return "#b5651d"
        case "travel": return "#005f73"
        case "people": return "#7b2cbf"
        case "favorites": return "#9d0208"
        default: return "#222831"
        }
    }

    /// A number that counts up from 0 when the card is shown.
    component CountUp: Text {
        textFormat: Text.PlainText
        property int value: 0
        property real shown: card.current || card.reduceMotion ? value : 0
        Behavior on shown {
            enabled: !card.reduceMotion
            NumberAnimation { duration: Motion.moving(900); easing.type: Easing.OutCubic }
        }
        text: Math.round(shown).toLocaleString(Qt.locale(), "f", 0)
        color: Theme.overlayText
        font.family: card.serifFamily
        font.pixelSize: 84
        font.weight: Font.Bold
    }
    component Caption: Text {
        textFormat: Text.PlainText
        Layout.fillWidth: true
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.WordWrap
        color: Qt.rgba(1, 1, 1, 0.9)
        font.pixelSize: 19
    }
    component Picture: Rectangle {
        property string source
        color: Qt.rgba(1, 1, 1, 0.12)
        radius: 10
        clip: true
        Image {
            anchors.fill: parent
            source: parent.source
            fillMode: Image.PreserveAspectCrop
            asynchronous: true
            sourceSize: Qt.size(parent.width * 2, parent.height * 2)
        }
    }

    Rectangle {
        anchors.fill: parent
        radius: 22
        gradient: Gradient {
            GradientStop { position: 0; color: Qt.lighter(card.tint, 1.25) }
            GradientStop { position: 1; color: Qt.darker(card.tint, 1.6) }
        }
    }

    // A big picture behind the text for the cards about one photo.
    Picture {
        anchors.fill: parent
        anchors.margins: 0
        radius: 22
        visible: ["busiestDay", "pets", "firstSnow", "firstBeach"].indexOf(card.cardData.kind) >= 0
        source: card.cardData.cover || ""
        Rectangle {
            anchors.fill: parent
            gradient: Gradient {
                GradientStop { position: 0.35; color: "transparent" }
                GradientStop { position: 1; color: Theme.scrimStrong }
            }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 28
        spacing: Theme.spacingL

        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            color: Theme.overlayTextSecondary
            font.pixelSize: 15
            font.weight: Font.DemiBold
            font.letterSpacing: 2
            text: {
                switch (card.cardData.kind) {
                case "intro": return qsTr("Your year in photos").toUpperCase()
                case "busiestDay": return qsTr("Busiest day").toUpperCase()
                case "topMonth": return qsTr("Top month").toUpperCase()
                case "streak": return qsTr("Longest streak").toUpperCase()
                case "travel": return qsTr("On the move").toUpperCase()
                case "people": return qsTr("Your people").toUpperCase()
                case "pets": return qsTr("Pet of the year").toUpperCase()
                case "firstSnow": return qsTr("First snow").toUpperCase()
                case "firstBeach": return qsTr("First beach day").toUpperCase()
                case "favorites": return qsTr("Favorites").toUpperCase()
                case "bestOf": return qsTr("Best of %1").arg(card.cardData.year).toUpperCase()
                }
                return ""
            }
        }

        // Intro: the year over a mosaic of its best photos.
        GridLayout {
            Layout.fillWidth: true
            Layout.preferredHeight: 300
            visible: card.cardData.kind === "intro" || card.cardData.kind === "bestOf"
            columns: 3
            rowSpacing: Theme.spacingS
            columnSpacing: Theme.spacingS
            Repeater {
                model: (card.cardData.kind === "intro" || card.cardData.kind === "bestOf") && card.cardData.pictures ? card.cardData.pictures : []
                delegate: Picture {
                    required property string modelData
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    source: modelData
                }
            }
        }

        Item { Layout.fillHeight: true; visible: card.cardData.kind !== "bestOf" }

        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            visible: card.cardData.kind === "intro"
            text: card.cardData.year || ""
            color: Theme.overlayText
            font.family: card.serifFamily
            font.pixelSize: 96
            font.weight: Font.Bold
        }
        Caption {
            visible: card.cardData.kind === "intro"
            text: qsTr("%n photo(s)", "", card.cardData.photos || 0) + (card.cardData.videos > 0 ? " · " + qsTr("%n video(s)", "", card.cardData.videos) : "")
        }

        CountUp {
            Layout.alignment: Qt.AlignHCenter
            visible: ["busiestDay", "topMonth", "streak", "favorites", "pets"].indexOf(card.cardData.kind) >= 0
            value: card.cardData.kind === "streak" ? (card.cardData.days || 0) : (card.cardData.count || 0)
        }
        Caption {
            visible: text.length > 0
            text: {
                switch (card.cardData.kind) {
                case "busiestDay": return qsTr("photos on %1").arg(card.cardData.date)
                case "topMonth": return qsTr("photos in %1").arg(card.cardData.month)
                case "streak": return qsTr("days in a row with photos\n%1").arg(card.cardData.range)
                case "favorites": return qsTr("favorites this year")
                case "pets": return card.cardData.name === "cat" ? qsTr("photos of your cat") : qsTr("photos of your dog")
                case "firstSnow":
                case "firstBeach": return card.cardData.date
                }
                return ""
            }
        }

        // Top month: the twelve months as bars.
        Row {
            Layout.alignment: Qt.AlignHCenter
            visible: card.cardData.kind === "topMonth"
            spacing: Theme.spacingS
            Layout.preferredHeight: 120
            Repeater {
                model: card.cardData.kind === "topMonth" ? card.cardData.months : []
                delegate: Rectangle {
                    required property int modelData
                    readonly property int peak: Math.max.apply(null, card.cardData.months)
                    width: 18
                    anchors.bottom: parent.bottom
                    height: Math.max(3, 120 * modelData / Math.max(1, peak) * (card.current || card.reduceMotion ? 1 : 0))
                    radius: 4
                    color: modelData === peak ? Theme.overlayText : Qt.rgba(1, 1, 1, 0.45)
                    Behavior on height { enabled: !card.reduceMotion; NumberAnimation { duration: Motion.moving(700); easing.type: Easing.OutCubic } }
                }
            }
        }

        // On the move.
        ColumnLayout {
            Layout.fillWidth: true
            visible: card.cardData.kind === "travel"
            spacing: 14
            Repeater {
                model: card.cardData.kind === "travel" ? [
                    { value: card.cardData.places, label: qsTr("places") },
                    { value: card.cardData.countries, label: qsTr("countries") },
                    { value: card.cardData.kilometres, label: qsTr("km between them, as the crow flies") }
                ].filter(r => r.value > 0) : []
                delegate: ColumnLayout {
                    id: columnDelegate
                    required property var modelData
                    Layout.fillWidth: true
                    spacing: 0
                    CountUp { Layout.alignment: Qt.AlignHCenter; value: columnDelegate.modelData.value; font.pixelSize: 54 }
                    Caption { text: columnDelegate.modelData.label }
                }
            }
            Caption { text: card.cardData.placeNames || ""; font.italic: true; font.family: card.serifFamily }
        }

        // Your people: round faces.
        Flow {
            Layout.fillWidth: true
            visible: card.cardData.kind === "people"
            spacing: 14
            Repeater {
                model: card.cardData.kind === "people" ? card.cardData.people : []
                delegate: Column {
                    id: columnDelegate2
                    required property var modelData
                    width: 92
                    spacing: Theme.spacingXs
                    Rectangle {
                        width: 92
                        height: 92
                        radius: height / 2
                        clip: true
                        color: Qt.rgba(1, 1, 1, 0.15)
                        Image { anchors.fill: parent; source: columnDelegate2.modelData.cover; fillMode: Image.PreserveAspectCrop; asynchronous: true }
                    }
                    Text { textFormat: Text.PlainText; width: parent.width; horizontalAlignment: Text.AlignHCenter; elide: Text.ElideRight; color: Theme.overlayText; font.pixelSize: 15; text: columnDelegate2.modelData.name }
                    Text { width: parent.width; horizontalAlignment: Text.AlignHCenter; color: Theme.overlayTextTertiary; font.pixelSize: 13; text: qsTr("%n photo(s)", "", columnDelegate2.modelData.count) }
                }
            }
        }

        // Favorites: four of them.
        GridLayout {
            Layout.fillWidth: true
            Layout.preferredHeight: 220
            visible: card.cardData.kind === "favorites"
            columns: 2
            Repeater {
                model: card.cardData.kind === "favorites" && card.cardData.pictures ? card.cardData.pictures : []
                delegate: Picture { required property string modelData; Layout.fillWidth: true; Layout.fillHeight: true; source: modelData }
            }
        }

        Item { Layout.fillHeight: true; visible: card.cardData.kind === "bestOf" || card.cardData.kind === "travel" }
    }
}
