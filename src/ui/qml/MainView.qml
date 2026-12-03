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
    readonly property alias sidebar: sidebar // d8-quality: the editable sidebar (Edit Sidebar…, automation)

    function navigate(target, args) {
        args = args || {}
        // Discover: the search page stays while its words change (its chips are kept).
        if (target === "search" && pages.currentItem && pages.currentItem.isSearchPage) {
            if (args.filtersJson)
                pages.currentItem.search.setFiltersJson(args.filtersJson)
            else
                pages.currentItem.text = args.text || ""
            if (args.submit)
                pages.currentItem.submit()
            sidebar.highlight = "search"
            return
        }
        // photographer: "Show Similar" is pushed over the page it came from (Back returns there).
        if (target === "similar" && pages.depth > 0) {
            pages.push(owned(pageFor(target, args)))
            return
        }
        const drill = target === "album" || target === "place" || target === "memory" || target === "yearReview"
        const drillsFromHere = target === "memory" || target === "yearReview" ? (destination === "memories" || destination === "library")
                                                   : (destination === "albums" || destination === "shared" || destination === "places")
        if (drill && pages.depth > 0 && drillsFromHere) {
            pages.push(owned(pageFor(target, args)))
        } else {
            destination = target
            params = args
            // d8-quality: a page of another sidebar row replaces the whole stack with the replace transition (Motion).
            if (pages.depth > 0)
                pages.replace(null, owned(pageFor(target, args)))
            else
                pages.push(owned(pageFor(target, args)))
        }
        if (target === "memory" || target === "yearReview")
            sidebar.highlight = "memories"
        else if (target === "smartAlbum")
            sidebar.highlight = "smart:" + args.smartAlbumId
        else if (drill)
            sidebar.highlight = target === "album" && args.albumId ? args.albumId : (target === "place" ? "places" : target)
        else
            sidebar.highlight = target === "library" && args.kind ? "library" : target === "map" ? "places" : target
    }

    // linux-polish: StackView does not destroy pages pushed as objects. Without this every page left by navigation or
    // Back stayed alive with its models, timers and open dialogs (an album's share dialog stayed on screen over the
    // next page).
    function owned(page) {
        page.StackView.removed.connect(() => page.destroy())
        return page
    }

    function pageFor(target, args) {
        switch (target) {
        case "library":
            return libraryPage.createObject(pages, { kind: args.kind || "all" })
        case "recent": // what reached the server lately: a backup, an import, the phone's uploads (newest first)
            return collectionPage.createObject(pages, { title: qsTr("Recently Added"), source: "recent", sectionHeaders: false,
                                                        note: qsTr("Last 30 days"),
                                                        emptyText: qsTr("Nothing was added to your Nextcloud in the last 30 days. New photos from a backup, an import or your phone show up here first.") })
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
        // Discover: the Archive behind authentication, search with chips, memories, smart albums.
        case "archive":
            return archivePage.createObject(pages)
        case "search": {
            const page = searchPage.createObject(pages, { text: args.text || "" })
            if (args.filtersJson)
                page.search.setFiltersJson(args.filtersJson)
            if (args.submit)
                page.submit()
            return page
        }
        case "memories":
            return memoriesPage.createObject(pages)
        case "memory":
            return memoryPage.createObject(pages, { memoryId: args.memoryId || "", memoryTitle: args.title || "",
                                                    memorySubtitle: args.subtitle || "", fileIds: args.fileIds || "",
                                                    albumName: args.albumName || "",
                                                    memoryKind: args.kind || "" /* Films */ })
        case "smartAlbum":
            return smartAlbumPage.createObject(pages, { smartAlbumId: args.smartAlbumId || "" })
        // Films: the year in review (Apple §15.1 MF-3).
        case "yearReview":
            return yearReviewPage.createObject(pages, { year: parseInt(args.year) || 0 })
        // Discover: map, people, tags, folders.
        case "map":
            return mapPage.createObject(pages)
        case "people":
            return peoplePage.createObject(pages)
        case "tags":
            return tagsPage.createObject(pages)
        case "folders":
            return foldersPage.createObject(pages)
        case "backup": // D3 (lost in the discover-b merge: the sidebar's Backup row opened the Library)
            return backupPage.createObject(pages)
        // core-finish: Utilities › Recently deleted
        case "trash":
            return trashPage.createObject(pages)
        case "cleanup":
            return cleanupPage.createObject(pages)
        // photographer: Utilities › Insights, "Show Similar"
        case "insights":
            return insightsPage.createObject(pages)
        case "similar":
            return similarPage.createObject(pages, { fileId: args.fileId || 0 })
        // delight-b: collage editor, postcard, sticker book, then and now, travel globe, weekly prompts, family library.
        case "collage":
        case "postcard":
        case "stickers":
        case "thenNow":
        case "travel":
        case "prompts":
        case "family": {
            const files = { collage: "CollagePage.qml", postcard: "PostcardPage.qml", stickers: "StickerBookPage.qml",
                            thenNow: "ThenNowPage.qml", travel: "GlobePage.qml", prompts: "PromptPage.qml", family: "FamilyPage.qml" }
            const component = Qt.createComponent(files[target])
            if (component.status === Component.Error)
                console.warn(component.errorString())
            return component.createObject(pages, args)
        }
        }
        return libraryPage.createObject(pages)
    }

    function focusSearch() {
        sidebar.focusSearch()
    }

    // Discover: the search page empties the field when its words became chips.
    function setSearchText(text) {
        sidebar.setSearchText(text)
    }
    function setSearchSummary(text) {
        sidebar.searchSummary = text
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
    Component { id: insightsPage; InsightsPage {} } // photographer
    Component { id: similarPage; SimilarPage {} } // photographer
    Component { id: archivePage; ArchivePage {} }
    Component { id: searchPage; SearchPage {} }
    Component { id: memoriesPage; MemoriesPage {} }
    Component { id: memoryPage; MemoryPage {} }
    Component { id: smartAlbumPage; SmartAlbumPage {} }
    Component { id: yearReviewPage; FilmYearReviewPage {} } // Films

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
            // d8-quality: platform motion (Motion.qml); with Reduce Motion only cross-fades. Drilling in slides from the
            // trailing side; another sidebar row's page fades in (Windows: rises a little, as NavigationView's entrance).
            pushEnter: Transition {
                NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Motion.fade; easing.type: Motion.enterEasing }
                NumberAnimation { property: "x"; from: Motion.pushDistance; to: 0; duration: Motion.normal; easing.type: Motion.enterEasing }
            }
            pushExit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Motion.fast > 0 ? Motion.fast : 100 } }
            popEnter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Motion.fade; easing.type: Motion.enterEasing } }
            popExit: Transition {
                NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Motion.fast > 0 ? Motion.fast : 100 }
                NumberAnimation { property: "x"; from: 0; to: Motion.pushDistance; duration: Motion.normal; easing.type: Motion.exitEasing }
            }
            replaceEnter: Transition {
                NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Motion.fade; easing.type: Motion.enterEasing }
                NumberAnimation { property: "y"; from: Theme.isWindows ? Motion.pushDistance / 2 : 0; to: 0; duration: Motion.normal; easing.type: Motion.enterEasing }
            }
            replaceExit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Motion.fast > 0 ? Motion.fast : 100 } }
            onCurrentItemChanged: {
                window.activeGrid = currentItem && currentItem.grid ? currentItem.grid : null
                // d8-quality: the page is a named page for screen readers (Orca said "page tab" without a name).
                const page = currentItem
                if (page && page.Accessible && !page.Accessible.name)
                    page.Accessible.name = page.title || (sidebar.rowSpecs[root.destination] || {}).text || ""
            }
        }
    }

    Component.onCompleted: {
        navigate("library", {})
        Qt.callLater(welcome.showIfNew) // a new account: what the app does, and the few choices worth making now
    }
    WelcomeDialog {
        id: welcome
        parent: Overlay.overlay
        anchors.centerIn: parent
    }
    // An account added (or switched to) in the app: its welcome too (MainView stays, so onCompleted doesn't run again).
    Connections {
        target: App
        function onSessionChanged() { Qt.callLater(welcome.showIfNew) }
    }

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
