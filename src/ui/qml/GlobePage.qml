// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// Travel (Apple §15.6, Apple TG-1…TG-3): the globe with the places and the trips' legs (Qt Quick 3D; the flat map
/// without it), the year or all years, the stats line and the trips newest first; "Countries" lists the countries per
/// continent with the share of the world's 195.
Page {
    id: page
    readonly property var grid: null
    property bool showCountries: false
    property int selectedTrip: -1
    readonly property alias globeModel: travel

    background: Rectangle { color: Theme.contentBackground }

    GlobeModel {
        id: travel
        session: App.session
        onChanged: page.selectedTrip = -1
    }
    property bool homeShown: false
    Timer {
        // Open on home once the history is there.
        interval: 300
        running: !page.homeShown && !travel.loading && !!globeLoader.item && Object.keys(travel.home).length > 0
        onTriggered: { page.homeShown = true; globeLoader.item.flyTo(travel.home.latitude, travel.home.longitude) }
    }

    function openPhotos(title, ids) {
        if (ids.length > 0)
            page.StackView.view.push(collectionComponent, { title: title, source: "ids", key: ids, sectionHeaders: true })
    }
    Component { id: collectionComponent; CollectionPage {} }

    function automation(argument) {
        const parts = argument.split(" ")
        switch (parts[0]) {
        case "year": travel.year = parseInt(parts[1]) || 0; return travel.statsText
        case "countries": page.showCountries = parts[1] !== "off"; return String(page.showCountries)
        case "trip": {
            const trip = travel.trips[parseInt(parts[1]) || 0]
            page.selectedTrip = parseInt(parts[1]) || 0
            if (trip && globeLoader.item) globeLoader.item.flyTo(trip.latitude, trip.longitude)
            return trip ? trip.title : "none"
        }
        case "fly": if (globeLoader.item) globeLoader.item.flyTo(parseFloat(parts[1]), parseFloat(parts[2])); return "flying"
        case "lookup": travel.lookUpCountries(); return String(travel.placesWithoutCountry)
        case "state": return JSON.stringify({ loading: travel.loading, stats: travel.statsText, trips: travel.trips.length,
                                              places: travel.places.length, legs: travel.legs.length, countries: travel.countryCount,
                                              texture: travel.textureSource, has3D: travel.has3D, lookingUp: travel.lookingUp,
                                              withoutCover: travel.trips.filter(t => !t.cover).map(t => t.title + " " + t.dates),
                                              globe: globeLoader.status === Loader.Ready ? String(globeLoader.source) : "not ready" })
        }
        return "unknown"
    }

    header: PageHeader {
        title: page.showCountries ? qsTr("Countries") : qsTr("Travel")
        subtitle: travel.loading ? qsTr("Finding your trips…") : travel.statsText
        showBack: page.showCountries || (page.StackView.view && page.StackView.view.depth > 1)
        onBackClicked: page.showCountries ? (page.showCountries = false) : page.StackView.view.pop()
        leading: ComboBox {
            id: yearBox
            implicitWidth: 130
            model: [qsTr("All Years")].concat(travel.years.map(y => String(y)))
            onActivated: index => travel.year = index === 0 ? 0 : travel.years[index - 1]
            //: Name of the control that chooses the year shown on the globe
            Accessible.name: qsTr("Year")
        }
        HeaderButton {
            visible: travel.placesWithoutCountry > 0
            text: travel.lookingUp ? qsTr("Looking Up Countries…") : qsTr("Look Up Countries")
            iconId: "search"
            enabled: !travel.lookingUp
            onClicked: lookupDialog.open()
        }
        HeaderButton {
            text: qsTr("Countries")
            iconId: "globe"
            primary: true
            checkable: true
            checked: page.showCountries
            onClicked: page.showCountries = !page.showCountries
        }
    }

    Dialog {
        id: lookupDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: qsTr("Look up countries with OpenStreetMap?")
        standardButtons: Dialog.Cancel | Dialog.Ok
        // create-finish: the text in a layout of a fixed width; a label sized from the dialog (parent.width,
        // availableWidth, contentWidth) made binding loops on the dialog's implicit size.
        ColumnLayout {
            width: 420
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("%n place(s) have no country. Their approximate location (rounded to about 1 km) is sent to OpenStreetMap's Nominatim service to find it; the answers are kept on this computer.",
                           "", travel.placesWithoutCountry)
            }
        }
        onAccepted: travel.lookUpCountries()
    }

    // MARK: Globe and trips
    RowLayout {
        anchors.fill: parent
        spacing: 0
        visible: !page.showCountries

        Loader {
            id: globeLoader
            Layout.fillWidth: true
            Layout.fillHeight: true
            source: travel.has3D ? "GlobeView3D.qml" : "GlobeFlatMap.qml"
            onStatusChanged: if (status === Loader.Error && travel.has3D) source = "GlobeFlatMap.qml"
            onLoaded: {
                if (item.textureSource !== undefined)
                    item.textureSource = Qt.binding(() => travel.textureSource)
                if (item.legs !== undefined) {
                    item.legs = Qt.binding(() => travel.legs)
                    item.places = Qt.binding(() => travel.places)
                    item.placeClicked.connect((id, name) => page.openPhotos(name, travel.placeItems(id)))
                }
            }
            BusyIndicator { anchors.centerIn: parent; running: travel.loading; visible: running }
        }

        Rectangle { Layout.fillHeight: true; implicitWidth: 1; color: Theme.separator }

        ColumnLayout {
            Layout.fillHeight: true
            Layout.fillWidth: false
            Layout.preferredWidth: Theme.isWindows ? 340 : 310
            Layout.maximumWidth: Layout.preferredWidth
            spacing: 0

            ColumnLayout {
                Layout.fillWidth: true
                Layout.margins: Theme.spacingXxl
                spacing: Theme.spacingXs
                Label {
                    textFormat: Text.PlainText
                    text: travel.year > 0 ? String(travel.year) : qsTr("All Years")
                    font: Theme.headingFont
                }
                Label {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: Theme.secondaryText
                    text: travel.stats.farthest ? qsTr("Farthest from home: %1, %2").arg(travel.stats.farthest).arg(travel.stats.farthestDistance)
                                                : qsTr("%n photo(s) with a location", "", travel.stats.items || 0)
                }
            }
            Label {
                Layout.leftMargin: Theme.spacingXxl
                //: Section heading, noun, plural: journeys
                text: qsTr("Trips")
                font: Theme.captionFont
                color: Theme.secondaryText
            }
            ListView {
                id: tripList
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                model: travel.trips
                ScrollBar.vertical: ScrollBar {}
                delegate: ItemDelegate {
                    id: tripRow
                    required property var modelData
                    required property int index
                    width: ListView.view.width
                    highlighted: page.selectedTrip === index
                    focusPolicy: Qt.StrongFocus // d8-quality
                    Accessible.name: modelData.title + ", " + modelData.dates
                    onClicked: {
                        page.selectedTrip = index
                        if (globeLoader.item)
                            globeLoader.item.flyTo(modelData.latitude, modelData.longitude)
                    }
                    contentItem: RowLayout {
                        spacing: Theme.spacingL
                        // create-finish: a placeholder while the cover loads or when it could not be loaded, and one more
                        // try after a failure (a cover asked for while many trips' covers load could fail and stay empty).
                        Rectangle {
                            Layout.preferredWidth: 52
                            Layout.preferredHeight: 52
                            color: Theme.placeholder
                            radius: 4
                            clip: true
                            Icon {
                                anchors.centerIn: parent
                                visible: tripCover.status !== Image.Ready
                                iconId: "place"
                                size: 20
                                color: Theme.tertiaryText
                            }
                            Image {
                                id: tripCover
                                property int attempt: 0
                                anchors.fill: parent
                                source: tripRow.modelData.cover.length === 0 ? ""
                                        : attempt === 0 ? tripRow.modelData.cover : tripRow.modelData.cover + "&retry=" + attempt
                                fillMode: Image.PreserveAspectCrop
                                asynchronous: true
                                sourceSize: Qt.size(104, 104)
                                onStatusChanged: if (status === Image.Error && attempt < 2) retryTimer.start()
                                Timer {
                                    id: retryTimer
                                    interval: 1500
                                    onTriggered: tripCover.attempt += 1
                                }
                            }
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 1
                            Label { textFormat: Text.PlainText; Layout.fillWidth: true; text: tripRow.modelData.title; elide: Text.ElideRight; font.weight: Font.DemiBold }
                            Label { textFormat: Text.PlainText; Layout.fillWidth: true; text: tripRow.modelData.dates; elide: Text.ElideRight; color: Theme.secondaryText; font: Theme.smallFont }
                            Label {
                                textFormat: Text.PlainText
                                Layout.fillWidth: true
                                text: qsTr("%n photo(s)", "", tripRow.modelData.count) + " · " + tripRow.modelData.distance
                                color: Theme.secondaryText
                                font: Theme.smallFont
                            }
                        }
                        IconToolButton {
                            visible: tripRow.highlighted
                            iconId: "grid"
                            ToolTip.visible: hovered || visualFocus
                            Accessible.name: ToolTip.text
                            ToolTip.text: qsTr("Show Photos")
                            onClicked: page.openPhotos(tripRow.modelData.title, travel.tripItems(tripRow.modelData.id))
                        }
                    }
                }
                Label {
                    anchors.centerIn: parent
                    width: parent.width - 32
                    visible: !travel.loading && travel.trips.length === 0
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    color: Theme.secondaryText
                    text: qsTr("Trips appear when your photos have locations away from home.")
                }
            }
        }
    }

    // MARK: Countries
    ScrollView {
        anchors.fill: parent
        visible: page.showCountries
        contentWidth: availableWidth
        ColumnLayout {
            width: parent.width
            spacing: Theme.spacing
            ColumnLayout {
                Layout.margins: Theme.margin
                spacing: Theme.spacingXs
                Label {
                    text: qsTr("%n countries", "", travel.countryCount)
                    font: Theme.headingFont
                }
                Label {
                    textFormat: Text.PlainText
                    text: qsTr("%1 of the world's 195 countries").arg(Math.round(travel.worldShare * 100) + " %")
                    color: Theme.secondaryText
                }
                ProgressBar {
                    Layout.preferredWidth: 320
                    value: travel.worldShare
                }
                Label {
                    visible: travel.placesWithoutCountry > 0
                    Layout.topMargin: Theme.spacingS
                    color: Theme.secondaryText
                    font: Theme.smallFont
                    text: qsTr("%n place(s) have no country yet.", "", travel.placesWithoutCountry)
                }
            }
            Repeater {
                model: travel.continents
                delegate: ColumnLayout {
                    id: continentBlock
                    required property var modelData
                    Layout.fillWidth: true
                    Layout.leftMargin: Theme.margin
                    Layout.rightMargin: Theme.margin
                    spacing: Theme.spacingS
                    Label {
                        textFormat: Text.PlainText
                        text: continentBlock.modelData.continent + " · " + continentBlock.modelData.countries.length
                        font: Theme.sectionFont
                    }
                    Flow {
                        Layout.fillWidth: true
                        spacing: Theme.spacingM
                        Repeater {
                            model: continentBlock.modelData.countries
                            delegate: ItemDelegate {
                                id: countryCard
                                required property var modelData
                                focusPolicy: Qt.StrongFocus // d8-quality: a Tab stop
                                width: 250
                                onClicked: page.openPhotos(modelData.name, travel.countryItems(modelData.code))
                                background: Rectangle {
                                    radius: Theme.cardRadius
                                    color: countryCard.hovered ? Theme.selectionFill : Theme.placeholder
                                }
                                contentItem: RowLayout {
                                    spacing: Theme.spacingL
                                    Label { textFormat: Text.PlainText; text: countryCard.modelData.flag; font.pixelSize: Theme.fontSize(30) }
                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 0
                                        Label { textFormat: Text.PlainText; Layout.fillWidth: true; text: countryCard.modelData.name; elide: Text.ElideRight; font.weight: Font.DemiBold }
                                        Label {
                                            textFormat: Text.PlainText
                                            Layout.fillWidth: true
                                            elide: Text.ElideRight
                                            color: Theme.secondaryText
                                            font: Theme.smallFont
                                            text: countryCard.modelData.years.join(", ") + " · " + qsTr("%n photo(s)", "", countryCard.modelData.count)
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
            Label {
                Layout.margins: Theme.margin
                visible: travel.countryCount === 0
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: Theme.secondaryText
                text: travel.placesWithoutCountry > 0 ? qsTr("Your server has no countries for your places. Use “Look Up Countries” to find them.")
                                                      : qsTr("Countries appear when your photos have locations.")
            }
            Item { implicitHeight: 12 }
        }
    }
}
