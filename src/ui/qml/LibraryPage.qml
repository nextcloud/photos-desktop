// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtCore
import QtQuick
import QtQuick.Controls
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// The timeline (Apple §7.1, §19.2): one filter menu (All, Photos, Videos, Favorites), the grid, sync state.
Page {
    id: page

    property string kind: "all"
    /// photographer: ratings and flags (`domain::CullFilter`: "all", "picks", "rating:3"…; Apple §15.2).
    property string cullFilter: "all"
    property alias grid: gridView.grid
    readonly property bool favoritesOnly: kind === "favorites"

    background: Rectangle { color: Theme.contentBackground }

    MediaModel {
        id: media
        session: App.session
        source: "timeline"
        kind: page.kind === "favorites" ? "all" : page.kind
        favoritesOnly: page.favoritesOnly
        cullFilter: page.cullFilter // photographer
    }

    /// For the automation hook (`page cull-filter <filter>`).
    function automation(command) {
        const parts = command.split(" ")
        if (parts[0] === "cull-filter") { page.cullFilter = parts[1] || "all"; return page.cullFilter }
        return "unknown"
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
            //: Button that opens the filter menu: which photos the library shows
            text: qsTr("Show")
            iconId: "filter"
            primary: true
            checkable: false
            highlighted: page.kind !== "all" || page.cullFilter !== "all"
            onClicked: filterMenu.popup(filterButton, 0, filterButton.height)
            Menu {
                id: filterMenu
                MenuItem { text: qsTr("All Items"); checkable: true; checked: page.kind === "all"; onTriggered: page.kind = "all" }
                MenuItem { text: qsTr("Photos"); checkable: true; checked: page.kind === "photos"; onTriggered: page.kind = "photos" }
                MenuItem { text: qsTr("Videos"); checkable: true; checked: page.kind === "videos"; onTriggered: page.kind = "videos" }
                MenuItem { text: qsTr("Favorites"); checkable: true; checked: page.kind === "favorites"; onTriggered: page.kind = "favorites" }
                // photographer: Ratings and Flags (Apple §15.2, §19.2), a condition of the grid query.
                Menu {
                    title: qsTr("Ratings and Flags")
                    MenuItem { text: qsTr("All Items"); checkable: true; checked: page.cullFilter === "all"; onTriggered: page.cullFilter = "all" }
                    //: Filter: only photos marked as picks (keepers)
                    MenuItem { text: qsTr("Picks"); checkable: true; checked: page.cullFilter === "picks"; onTriggered: page.cullFilter = "picks" }
                    MenuItem { text: qsTr("Unflagged"); checkable: true; checked: page.cullFilter === "unflagged"; onTriggered: page.cullFilter = "unflagged" }
                    MenuItem { text: qsTr("Hide Rejected"); checkable: true; checked: page.cullFilter === "notRejected"; onTriggered: page.cullFilter = "notRejected" }
                    //: Filter: only photos marked as rejected
                    MenuItem { text: qsTr("Rejected"); checkable: true; checked: page.cullFilter === "rejected"; onTriggered: page.cullFilter = "rejected" }
                    MenuSeparator {}
                    Repeater {
                        model: 5
                        delegate: MenuItem {
                            required property int index
                            text: index === 4 ? "★★★★★" : qsTr("%1 or More").arg("★".repeat(index + 1))
                            checkable: true
                            checked: page.cullFilter === "rating:" + (index + 1)
                            onTriggered: page.cullFilter = "rating:" + (index + 1)
                        }
                    }
                    MenuItem { text: qsTr("Unrated"); checkable: true; checked: page.cullFilter === "unrated"; onTriggered: page.cullFilter = "unrated" }
                    MenuSeparator {}
                    MenuItem { action: Commands.all.autoAdvance }
                    MenuItem { action: Commands.all.deleteRejected }
                }
                MenuSeparator {}
                MenuItem { action: Commands.all.squareTiles }
            }
        }
        // Uploads while they run (feat/qt-upload)
        TransfersButton {}
        HeaderButton {
            text: qsTr("Zoom Out")
            iconId: "zoom-out"
            shortcut: "Ctrl+-"
            onClicked: gridView.grid.zoomOut()
        }
        HeaderButton {
            text: qsTr("Zoom In")
            iconId: "zoom-in"
            shortcut: "Ctrl++"
            onClicked: gridView.grid.zoomIn()
        }
        // The library syncs by itself: the button only shows while a sync runs (spinning) or when it could not reach the
        // server (offline, failed: try again). Sync Now stays in the menus (Ctrl+Shift+R).
        HeaderButton {
            id: syncButton
            readonly property bool trouble: !!App.session && (App.session.syncState === 4 || App.session.syncState === 5)
            visible: !!App.session && (App.session.syncing || trouble)
            text: trouble ? qsTr("Try to Sync Again") : qsTr("Syncing…")
            iconId: App.session && App.session.syncState === 4 ? "offline" : "sync"
            enabled: !!App.session && !App.session.syncing
            onClicked: App.session.syncNow()
            RotationAnimator on rotation {
                running: !!App.session && App.session.syncing
                from: 0; to: 360; duration: Motion.spin; loops: Animation.Infinite
                onRunningChanged: if (!running) syncButton.rotation = 0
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
        // Only over the photos of days: zoomed out to months or years (or scrolled into the timeline) the grid gets the
        // room. Back at the top it opens again (hysteresis, so the strip does not flicker while the grid moves).
        collapsed: gridView.grid.zoomLevel > 5 || page.scrolledIn
    }
    property bool scrolledIn: false
    Connections {
        target: gridView
        function onContentYChanged() {
            if (gridView.contentY > 80)
                page.scrolledIn = true
            else if (gridView.contentY <= 0)
                page.scrolledIn = false
        }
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
