// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// The films' rows of the Memories page (Apple §15.1 MF-3, §16.6 FS-1): a card per year with a review (≥ 30 photos)
/// and "Through the years" with the named people (Recognize).
ColumnLayout {
    id: rows
    spacing: Theme.spacingXl

    readonly property alias reviewModel: review

    FilmYearReviewModel {
        id: review
        session: App.session
    }

    Label {
        text: qsTr("Year in Review")
        font: Theme.sectionFont
        visible: review.years.length > 0
    }
    ListView {
        id: years
        Layout.fillWidth: true
        Layout.preferredHeight: 230
        visible: review.years.length > 0
        orientation: ListView.Horizontal
        spacing: Theme.spacingXl
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        keyNavigationEnabled: true
        ScrollBar.horizontal: ScrollBar { policy: ScrollBar.AsNeeded }
        model: review.years
        delegate: ItemDelegate {
            id: yearCard
            required property var modelData
            focusPolicy: Qt.StrongFocus // d8-quality: a Tab stop
            width: 130
            height: 220
            padding: 0
            hoverEnabled: true
            Accessible.name: qsTr("Year in Review %1").arg(modelData.year)
            onClicked: Navigator.navigate("yearReview", { year: modelData.year })
            background: Rectangle {
                radius: Theme.cardRadius
                color: Theme.placeholder
                clip: true
                Image {
                    anchors.fill: parent
                    source: yearCard.modelData.cover
                    fillMode: Image.PreserveAspectCrop
                    asynchronous: true
                    sourceSize: Qt.size(260, 440)
                    scale: yearCard.hovered && Motion.moves ? 1.03 : 1 // not with Reduce Motion, as the memory cards
                    Behavior on scale { NumberAnimation { duration: Motion.normal; easing.type: Motion.enterEasing } }
                }
                Rectangle {
                    anchors.fill: parent
                    radius: parent.radius
                    gradient: Gradient {
                        GradientStop { position: 0.3; color: "transparent" }
                        GradientStop { position: 0.65; color: Qt.rgba(0, 0, 0, 0.55) } // d8-quality: contrast of the text
                        GradientStop { position: 1; color: Theme.scrimStrong }
                    }
                }
                Rectangle {
                    anchors.fill: parent
                    radius: parent.radius
                    color: "transparent"
                    border.width: yearCard.visualFocus ? 2 : 0
                    border.color: Theme.accent
                }
            }
            contentItem: Item {
                Column {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    anchors.margins: Theme.spacingL
                    Text {
                        textFormat: Text.PlainText
                        text: yearCard.modelData.year
                        color: Theme.overlayText
                        font.family: yearFont.serifFamily
                        font.pixelSize: Theme.fontSize(30)
                        font.weight: Font.Bold
                    }
                    Text {
                        text: qsTr("%n photo(s)", "", yearCard.modelData.photos)
                        color: Qt.rgba(1, 1, 1, 0.92) // d8-quality: contrast over photos
                        font: Theme.smallFont
                    }
                }
            }
        }
    }
    FilmController { id: yearFont }

    Label {
        text: qsTr("Through the Years")
        font: Theme.sectionFont
        visible: review.loaded
    }
    Label {
        Layout.fillWidth: true
        visible: review.loaded && review.people.length === 0
        wrapMode: Text.Wrap
        color: Theme.secondaryText
        text: App.session && App.session.features.recognize
              ? qsTr("Name the people the Recognize app found to watch them grow up through the years. A person needs at least six photos.")
              : qsTr("Through the years needs the Recognize app on your Nextcloud: it finds the faces the time-lapse is made of.")
    }
    Flow {
        Layout.fillWidth: true
        visible: review.people.length > 0
        spacing: Theme.spacingXxl
        Repeater {
            model: review.people
            delegate: ItemDelegate {
                id: person
                required property var modelData
                focusPolicy: Qt.StrongFocus // d8-quality: a Tab stop
                width: 96
                height: 130
                padding: 0
                Accessible.name: qsTr("Through the years: %1").arg(modelData.name)
                onClicked: Navigator.playThroughTheYears(modelData.name)
                background: Item {}
                contentItem: Column {
                    spacing: Theme.spacingS
                    FaceCover {
                        width: 96
                        height: 96
                        anchors.horizontalCenter: parent.horizontalCenter
                        fileId: person.modelData.fileId
                        etag: person.modelData.etag
                        faceBox: person.modelData.box
                    }
                    Label {
                        textFormat: Text.PlainText
                        width: parent.width
                        horizontalAlignment: Text.AlignHCenter
                        elide: Text.ElideRight
                        text: person.modelData.name
                    }
                }
            }
        }
    }
}
