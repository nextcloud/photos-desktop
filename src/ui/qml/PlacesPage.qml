// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// The places the server found (Apple §7.8): the Grid mode of Places (the map is MapPage).
Page {
    id: page
    readonly property var grid: null

    background: Rectangle { color: Theme.contentBackground }

    PlaceModel {
        id: places
        session: App.session
    }

    header: PageHeader {
        title: qsTr("Places")
        subtitle: qsTr("%n place(s)", "", places.count)
        leading: PlacesModeSwitch { mode: "grid" }
        HeaderButton {
            text: qsTr("Refresh")
            iconId: "refresh"
            onClicked: App.session.refreshPlaces(true)
        }
    }

    GridView {
        id: gridView
        anchors.fill: parent
        anchors.margins: Theme.margin
        anchors.rightMargin: Theme.margin - 12
        clip: true
        model: places
        readonly property int columns: Math.max(2, Math.floor(width / 200))
        cellWidth: Math.floor(width / columns)
        cellHeight: cellWidth + 56
        focus: true
        keyNavigationEnabled: true
        ScrollBar.vertical: ScrollBar {}
        delegate: AlbumCard {
            required property string name
            required property string country
            required property int itemCount
            required property var cover
            required property string coverEtag
            width: gridView.cellWidth - 12
            height: gridView.cellHeight - 12
            cardTitle: name
            cardSubtitle: [country, qsTr("%n item(s)", "", itemCount)].filter(s => s.length > 0).join(" · ")
            coverFileId: cover
            coverEtagValue: coverEtag
            placeholderIcon: "place"
            offline: !!App.session && App.session.offline.pinned.indexOf("place:" + name) >= 0 // share-offline
            onOpened: Navigator.navigate("place", { name: name })
        }
    }

    Label {
        anchors.centerIn: parent
        visible: places.count === 0
        text: qsTr("No places yet. Photos with a location show up here once your server has looked at them.")
        color: Theme.secondaryText
        wrapMode: Text.Wrap
        width: Math.min(parent.width - 48, 420)
        horizontalAlignment: Text.AlignHCenter
    }

    Component.onCompleted: if (App.session) App.session.refreshPlaces(false)
}
