// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtCore
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// The timeline (Apple §7.1, §19.2): one filter menu (All, Photos, Videos, Favorites), the grid, sync state.
Page {
    id: page

    property string kind: "all"
    property alias grid: gridView.grid
    readonly property bool favoritesOnly: kind === "favorites"

    background: Rectangle { color: Theme.contentBackground }

    MediaModel {
        id: media
        session: App.session
        source: "timeline"
        kind: page.kind === "favorites" ? "all" : page.kind
        favoritesOnly: page.favoritesOnly
    }

    readonly property string kindTitle: kind === "photos" ? qsTr("Photos") : kind === "videos" ? qsTr("Videos")
                                       : kind === "favorites" ? qsTr("Favorites") : qsTr("Library")

    header: PageHeader {
        title: page.kindTitle
        subtitle: {
            if (!App.session)
                return ""
            if (App.session.syncing && App.session.syncState === 1)
                return App.session.syncText
            if (!media.loaded)
                return ""
            const photos = media.photoCount, videos = media.videoCount
            if (photos > 0 && videos > 0)
                return qsTr("%1 photos, %2 videos").arg(photos.toLocaleString(Qt.locale(), "f", 0)).arg(videos.toLocaleString(Qt.locale(), "f", 0))
            if (videos > 0)
                return qsTr("%n video(s)", "", videos)
            return qsTr("%n photo(s)", "", photos)
        }

        HeaderButton {
            id: filterButton
            text: qsTr("Show")
            iconId: "filter"
            primary: true
            checkable: false
            highlighted: page.kind !== "all"
            onClicked: filterMenu.popup(filterButton, 0, filterButton.height)
            Menu {
                id: filterMenu
                MenuItem { text: qsTr("All Items"); checkable: true; checked: page.kind === "all"; onTriggered: page.kind = "all" }
                MenuItem { text: qsTr("Photos"); checkable: true; checked: page.kind === "photos"; onTriggered: page.kind = "photos" }
                MenuItem { text: qsTr("Videos"); checkable: true; checked: page.kind === "videos"; onTriggered: page.kind = "videos" }
                MenuItem { text: qsTr("Favorites"); checkable: true; checked: page.kind === "favorites"; onTriggered: page.kind = "favorites" }
                MenuSeparator {}
                MenuItem { action: window.commands.squareTiles }
            }
        }
        // Uploads while they run (feat/qt-upload)
        TransfersButton {}
        HeaderButton {
            text: qsTr("Zoom Out")
            iconId: "zoom-out"
            onClicked: gridView.grid.zoomOut()
        }
        HeaderButton {
            text: qsTr("Zoom In")
            iconId: "zoom-in"
            onClicked: gridView.grid.zoomIn()
        }
        HeaderButton {
            text: qsTr("Sync Now")
            iconId: App.session && App.session.syncState === 4 ? "offline" : "sync"
            enabled: !!App.session && !App.session.syncing
            onClicked: App.session.syncNow()
            RotationAnimator on rotation {
                running: !!App.session && App.session.syncing
                from: 0; to: 360; duration: 1400; loops: Animation.Infinite
                onRunningChanged: if (!running) parent.rotation = 0
            }
        }
        HeaderButton {
            visible: Theme.isWindows // linux-polish: GNOME's primary menu is in the sidebar's header bar
            text: Theme.isGnome ? qsTr("Main Menu") : qsTr("More")
            iconId: Theme.isGnome ? "menu" : "more"
            onClicked: primaryMenu.popup(this, width - primaryMenu.width, height)
            PrimaryMenu { id: primaryMenu }
        }
    }

    // Discover: the memories strip above the grid when no filter is on (Settings › Library turns it off).
    Settings {
        id: discoverSettings
        category: "library"
        property bool showMemories: true
    }
    MemoriesStrip {
        id: memoriesStrip
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        active: page.kind === "all" && discoverSettings.showMemories
    }

    PhotoGridView {
        id: gridView
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: memoriesStrip.bottom
        anchors.bottom: parent.bottom
        model: media
        emptyTitle: page.kind === "videos" ? qsTr("No videos") : page.kind === "favorites" ? qsTr("No favourites yet") : qsTr("No photos yet")
        emptyText: App.session ? qsTr("Photos and videos in %1 on your Nextcloud show up here.")
                                 .arg((App.session.features.sourceFolders || ["/Photos"]).join(", ")) : ""
    }

    Component.onCompleted: gridView.grid.forceActiveFocus()
}
