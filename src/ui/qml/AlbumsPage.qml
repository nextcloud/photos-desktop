// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// All albums, or the shared ones, as cards (Apple §7.5, §17.4).
Page {
    id: page
    property string kind: "own"
    readonly property var grid: null

    background: Rectangle { color: Theme.contentBackground }

    AlbumModel {
        id: albums
        session: App.session
        kind: page.kind
    }

    header: PageHeader {
        title: page.kind === "shared" ? qsTr("Shared Albums") : qsTr("Albums")
        subtitle: qsTr("%n album(s)", "", albums.count)
        HeaderButton {
            visible: page.kind === "own"
            text: qsTr("New Album")
            iconId: "add"
            primary: true
            onClicked: { newAlbumDialog.pendingFileIds = []; newAlbumDialog.open() }
        }
        // Uploads while they run (feat/qt-upload)
        TransfersButton {}
        HeaderButton {
            text: qsTr("Refresh")
            iconId: "refresh"
            onClicked: App.session.refreshAlbums(true)
        }
    }

    GridView {
        id: gridView
        anchors.fill: parent
        anchors.margins: Theme.margin
        anchors.rightMargin: Theme.margin - 12
        clip: true
        model: albums
        readonly property int columns: Math.max(2, Math.floor(width / 220))
        cellWidth: Math.floor(width / columns)
        cellHeight: cellWidth + 56
        keyNavigationEnabled: true
        focus: true
        ScrollBar.vertical: ScrollBar {}
        delegate: AlbumCard {
            required property string albumId
            required property string title
            required property int itemCount
            required property var cover
            required property string coverEtag
            required property bool isShared
            required property string owner
            required property string dateText
            width: gridView.cellWidth - 12
            height: gridView.cellHeight - 12
            cardTitle: title
            cardSubtitle: [isShared && owner ? owner : "", qsTr("%n item(s)", "", itemCount), dateText].filter(s => s.length > 0).join(" · ")
            coverFileId: cover
            coverEtagValue: coverEtag
            livingAlbumId: albumId // delight-a: living covers
            placeholderIcon: isShared ? "shared" : "album"
            offline: !!App.session && App.session.offline.pinned.indexOf("album:" + albumId) >= 0 // share-offline
            onOpened: window.navigate("album", { albumId: albumId, title: title })
        }
    }

    ColumnLayout {
        anchors.centerIn: parent
        visible: albums.count === 0
        width: Math.min(parent.width - 48, 420)
        spacing: 10
        Icon {
            Layout.alignment: Qt.AlignHCenter
            iconId: page.kind === "shared" ? "shared" : "album"
            size: 56
            color: Theme.tertiaryText
        }
        Label {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            text: page.kind === "shared" ? qsTr("No shared albums") : qsTr("No albums yet")
            font: Theme.titleFont
        }
        Label {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            color: Theme.secondaryText
            text: page.kind === "shared" ? qsTr("Albums other people share with you appear here.")
                                         : qsTr("Collect photos in albums and share them with family and friends.")
        }
        Button {
            Layout.alignment: Qt.AlignHCenter
            visible: page.kind === "own"
            text: qsTr("New Album")
            highlighted: true
            onClicked: { newAlbumDialog.pendingFileIds = []; newAlbumDialog.open() }
        }
    }

    Component.onCompleted: if (App.session) App.session.refreshAlbums(false)
}
