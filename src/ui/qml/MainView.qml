// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// Sidebar and pages (SPEC §6.3): the slim sidebar of the Apple Mac app, adapted per platform.
Item {
    id: root

    property string destination: "library"
    property var params: ({})

    function navigate(target, args) {
        args = args || {}
        const drill = target === "album" || target === "place"
        if (drill && pages.depth > 0 && (destination === "albums" || destination === "shared" || destination === "places")) {
            pages.push(pageFor(target, args))
        } else {
            destination = target
            params = args
            pages.clear()
            pages.push(pageFor(target, args))
        }
        if (drill)
            sidebar.highlight = target === "album" && args.albumId ? args.albumId : (target === "place" ? "places" : target)
        else
            sidebar.highlight = target === "library" && args.kind ? "library" : target === "map" ? "places" : target
    }

    function pageFor(target, args) {
        switch (target) {
        case "library":
            return libraryPage.createObject(pages, { kind: args.kind || "all" })
        case "favorites":
            return collectionPage.createObject(pages, { title: qsTr("Favorites"), source: "timeline", favoritesOnly: true,
                                                        emptyText: qsTr("Mark photos as favourites with the heart, and they show up here.") })
        case "albums":
            return albumsPage.createObject(pages, { kind: "own" })
        case "shared":
            return albumsPage.createObject(pages, { kind: "shared" })
        case "album":
            return collectionPage.createObject(pages, { title: args.title || "", source: "album", key: args.albumId,
                                                        albumId: args.albumId, sectionHeaders: false,
                                                        emptyText: qsTr("This album is empty. Select photos in your library and add them with “Add to Album”.") })
        case "places":
            // Discover: the map, or the server's places as a grid when chosen (Apple §19.1).
            if (App.session && App.session.features.places && MapSettings.placesMode === "grid")
                return placesPage.createObject(pages)
            return mapPage.createObject(pages)
        case "place":
            return collectionPage.createObject(pages, { title: args.name, source: "place", key: args.name, placeName: args.name })
        case "archive":
            return collectionPage.createObject(pages, { title: qsTr("Archive"), source: "archive",
                                                        emptyText: qsTr("Archived photos are hidden from the library. Archive photos from their menu.") })
        case "backup": // D3
            return backupPage.createObject(pages)
        case "search":
            return collectionPage.createObject(pages, { title: qsTr("Search"), source: "search", key: args.text || "", isSearch: true })
        // Discover: map, people, tags, folders.
        case "map":
            return mapPage.createObject(pages)
        case "people":
            return peoplePage.createObject(pages)
        case "tags":
            return tagsPage.createObject(pages)
        case "folders":
            return foldersPage.createObject(pages)
        // core-finish: Utilities › Recently deleted
        case "trash":
            return trashPage.createObject(pages)
        case "cleanup":
            return cleanupPage.createObject(pages)
        }
        return libraryPage.createObject(pages)
    }

    function focusSearch() {
        sidebar.focusSearch()
    }

    Component { id: libraryPage; LibraryPage {} }
    Component { id: collectionPage; CollectionPage {} }
    Component { id: albumsPage; AlbumsPage {} }
    Component { id: placesPage; PlacesPage {} }
    // Discover
    Component { id: mapPage; MapPage {} }
    Component { id: peoplePage; PeoplePage {} }
    Component { id: tagsPage; TagsPage {} }
    Component { id: foldersPage; FoldersPage {} }
    Component { id: backupPage; BackupPage {} } // D3
    Component { id: trashPage; TrashPage {} } // core-finish
    Component { id: cleanupPage; CleanupPage {} } // core-finish

    SplitView {
        anchors.fill: parent
        orientation: Qt.Horizontal

        handle: Rectangle {
            implicitWidth: 1
            color: Theme.separator
        }

        Sidebar {
            id: sidebar
            visible: window.sidebarVisible
            SplitView.preferredWidth: Theme.sidebarWidth
            SplitView.minimumWidth: 190
            SplitView.maximumWidth: 380
            onNavigateRequested: (target, args) => root.navigate(target, args)
        }

        StackView {
            id: pages
            SplitView.fillWidth: true
            clip: true
            background: Rectangle { color: Theme.contentBackground }
            pushEnter: Transition {
                NumberAnimation { property: "opacity"; from: 0; to: 1; duration: 160; easing.type: Easing.OutCubic }
                NumberAnimation { property: "x"; from: 24; to: 0; duration: 200; easing.type: Easing.OutCubic }
            }
            pushExit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: 120 } }
            popEnter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: 160 } }
            popExit: Transition {
                NumberAnimation { property: "opacity"; from: 1; to: 0; duration: 120 }
                NumberAnimation { property: "x"; from: 0; to: 24; duration: 160 }
            }
            replaceEnter: pushEnter
            replaceExit: pushExit
            onCurrentItemChanged: window.activeGrid = currentItem && currentItem.grid ? currentItem.grid : null
        }
    }

    Component.onCompleted: navigate("library", {})

    // Back with Alt+Left / the mouse's back button, as browsers and file managers do.
    Shortcut {
        sequences: [StandardKey.Back]
        enabled: pages.depth > 1 && !window.viewerActive
        onActivated: pages.pop()
    }
    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.BackButton
        onClicked: if (pages.depth > 1) pages.pop()
        z: -1
    }

    readonly property alias stack: pages
}
