// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// Sidebar and pages (SPEC §6.2): the slim sidebar of the Apple Mac app, adapted per platform.
Item {
    id: root

    property string destination: "library"
    property var params: ({})
    readonly property alias sidebar: sidebar // d8-quality: the editable sidebar (Edit Sidebar…, automation)

    /// The route table: every page the window shows, by name. navigate() and everything that goes somewhere (the
    /// sidebar, links from outside, the command palette, automation's `navigate`) use it; a name that is not here is
    /// warned about and opens nothing.
    ///  - `component`, `props(args)`: the page and its properties from the arguments;
    ///  - `args`: the argument names the route takes (others are warned about); the first one is what automation's
    ///    `navigate <name> <text>` fills;
    ///  - `highlight`: the sidebar row shown as current — a name or a function of the arguments (default: the name);
    ///  - `parents`: the destinations it is pushed over (Back returns there); from elsewhere it replaces the stack;
    ///  - `over`: pushed over whatever page is shown;
    ///  - `via`, `enter(page, args)`: opened from its overview page (a person from People), which is shown first;
    ///  - `update(page, args)`: the page in front takes the new arguments itself (true when it did).
    readonly property var routes: ({
        library: { component: libraryPage, args: ["kind"], props: args => ({ kind: args.kind || "all" }) },
        // What reached the server lately: a backup, an import, the phone's uploads (newest first).
        recent: { component: collectionPage,
                  props: () => ({ title: qsTr("Recently Added"), source: "recent", sectionHeaders: false, note: qsTr("Last 30 days"),
                                  emptyText: qsTr("Nothing was added to your Nextcloud in the last 30 days. New photos from a backup, an import or your phone show up here first.") }) },
        favorites: { component: collectionPage,
                     props: () => ({ title: qsTr("Favorites"), source: "timeline", favoritesOnly: true,
                                     emptyText: qsTr("Mark photos as favourites with the heart, and they show up here.") }) },
        albums: { component: albumsPage, props: () => ({ kind: "own" }) },
        shared: { component: albumsPage, props: () => ({ kind: "shared" }) },
        album: { component: collectionPage, args: ["albumId", "title"], parents: ["albums", "shared", "places"],
                 highlight: args => args.albumId || "album",
                 props: args => ({ title: args.title || "", source: "album", key: args.albumId, albumId: args.albumId, sectionHeaders: false,
                                   emptyText: qsTr("This album is empty. Select photos in your library and add them with “Add to Album”.") }) },
        // Discover: the map, or the server's places as a grid when chosen (Apple §19.1).
        places: { component: App.session && App.session.features.places && MapSettings.placesMode === "grid" ? placesPage : mapPage },
        place: { component: collectionPage, args: ["name"], parents: ["albums", "shared", "places"], highlight: "places",
                 props: args => ({ title: args.name, source: "place", key: args.name, placeName: args.name }) },
        map: { component: mapPage, highlight: "places" },
        // Discover: the Archive behind authentication, search with chips, memories, smart albums.
        archive: { component: archivePage },
        search: { component: searchPage, args: ["text", "filtersJson", "submit"], props: args => ({ text: args.text || "" }),
                  enter: (page, args) => {
                      if (args.filtersJson)
                          page.search.setFiltersJson(args.filtersJson)
                      if (args.submit)
                          page.submit()
                  },
                  // The search page stays while its words change (its chips are kept).
                  update: (page, args) => {
                      if (!page.isSearchPage)
                          return false
                      if (args.filtersJson)
                          page.search.setFiltersJson(args.filtersJson)
                      else
                          page.text = args.text || ""
                      if (args.submit)
                          page.submit()
                      return true
                  } },
        memories: { component: memoriesPage },
        memory: { component: memoryPage, args: ["memoryId", "title", "subtitle", "fileIds", "albumName", "kind"],
                  parents: ["memories", "library"], highlight: "memories",
                  props: args => ({ memoryId: args.memoryId || "", memoryTitle: args.title || "", memorySubtitle: args.subtitle || "",
                                    fileIds: args.fileIds || "", albumName: args.albumName || "", memoryKind: args.kind || "" /* Films */ }) },
        smartAlbum: { component: smartAlbumPage, args: ["smartAlbumId"], highlight: args => "smart:" + args.smartAlbumId,
                      props: args => ({ smartAlbumId: args.smartAlbumId || "" }) },
        // Films: the year in review (Apple §15.1 MF-3).
        yearReview: { component: yearReviewPage, args: ["year"], parents: ["memories", "library"], highlight: "memories",
                      props: args => ({ year: parseInt(args.year) || 0 }) },
        // Discover: people, tags, folders; one person or tag opens from its overview (Back returns there).
        people: { component: peoplePage },
        person: { via: "people", args: ["name", "isNamed"], highlight: "people",
                  enter: (page, args) => page.openPerson(args.name, args.isNamed !== false) },
        tags: { component: tagsPage },
        tag: { via: "tags", args: ["name", "tagId"], highlight: "tags",
               enter: (page, args) => args.tagId ? page.openTag(args.tagId, args.name || "") : page.openTagNamed(args.name) },
        folders: { component: foldersPage },
        folder: { component: foldersPage, args: ["path"], highlight: "folders", props: args => ({ folderPath: args.path || "" }) },
        backup: { component: backupPage }, // D3
        // core-finish: Utilities › Recently deleted
        trash: { component: trashPage },
        cleanup: { component: cleanupPage },
        // photographer: Utilities › Insights; "Show Similar" is pushed over the page it came from (Back returns there).
        insights: { component: insightsPage },
        similar: { component: similarPage, args: ["fileId"], over: true, props: args => ({ fileId: args.fileId || 0 }) },
        // delight-b: then and now, travel globe, weekly prompts, family library, sticker book; the collage and the
        // postcard open over a page with their photos (Main.qml openDelightPage).
        stickers: { component: stickersPage },
        thenNow: { component: thenNowPage },
        travel: { component: travelPage },
        prompts: { component: promptsPage },
        family: { component: familyPage },
        collage: { component: collagePage },
        postcard: { component: postcardPage }
    })

    /// Whether `target` names a page (links from outside ask before they navigate).
    function hasRoute(target) {
        return routes[target] !== undefined
    }

    /// The sidebar row that is current for a route and its arguments.
    function highlightFor(target, args) {
        const route = routes[target]
        if (!route || route.highlight === undefined)
            return target
        return typeof route.highlight === "function" ? route.highlight(args || {}) : route.highlight
    }

    /// Shows the page of a route; false (and a warning) when there is no such route.
    function navigate(target, args) {
        args = args || {}
        const route = routes[target]
        if (!route) {
            console.warn("MainView.navigate: there is no page named \"" + target + "\"")
            return false
        }
        const known = route.args || []
        for (const name in args) {
            if (known.indexOf(name) < 0)
                console.warn("MainView.navigate: the page \"" + target + "\" takes no argument \"" + name + "\"")
        }
        if (route.update && pages.currentItem && route.update(pages.currentItem, args)) {
            sidebar.highlight = highlightFor(target, args)
            return true
        }
        if (route.via) {
            // Its overview first (kept when it is the page shown), then the page itself over it.
            if (destination !== route.via || pages.depth === 0)
                show(route.via, {})
            else if (pages.depth > 1)
                pages.pop(null, StackView.Immediate)
            route.enter(pages.currentItem, args)
        } else if (pages.depth > 0 && (route.over || (route.parents && route.parents.indexOf(destination) >= 0))) {
            pages.push(owned(pageFor(target, args)))
            if (route.over)
                return true // the sidebar's row stays
        } else {
            show(target, args)
        }
        sidebar.highlight = highlightFor(target, args)
        return true
    }

    /// The page of a sidebar row or another destination: it replaces the whole stack.
    function show(target, args) {
        destination = target
        params = args
        // d8-quality: a page of another sidebar row replaces the whole stack with the replace transition (Motion).
        if (pages.depth > 0)
            pages.replace(null, owned(pageFor(target, args)))
        else
            pages.push(owned(pageFor(target, args)))
    }

    // linux-polish: StackView does not destroy pages pushed as objects. Without this every page left by navigation or
    // Back stayed alive with its models, timers and open dialogs (an album's share dialog stayed on screen over the
    // next page).
    function owned(page) {
        page.StackView.removed.connect(() => page.destroy())
        return page
    }

    function pageFor(target, args) {
        const route = routes[target]
        const page = route.component.createObject(pages, route.props ? route.props(args) : {})
        if (route.enter)
            route.enter(page, args)
        return page
    }

    function focusSearch() {
        if (sidebarCollapsed)
            sidebarDrawer.open()
        sidebar.focusSearch()
    }

    /// SPEC §6.2: in a narrow window the sidebar leaves the row and opens over the page — from a button in the page
    /// header (GNOME's overlay sidebar, also on KDE and the Mac), on Windows from the rail of icons that stays
    /// (NavigationView's compact pane).
    readonly property bool sidebarCollapsed: width < 900
    readonly property bool railShown: sidebarCollapsed && Theme.isWindows && AppWindow.sidebarVisible
    function toggleSidebarOverlay() {
        if (sidebarDrawer.visible)
            sidebarDrawer.close()
        else
            sidebarDrawer.open()
    }
    onSidebarCollapsedChanged: if (!sidebarCollapsed) sidebarDrawer.close()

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
    // delight-b
    Component { id: stickersPage; StickerBookPage {} }
    Component { id: thenNowPage; ThenNowPage {} }
    Component { id: travelPage; GlobePage {} }
    Component { id: promptsPage; PromptPage {} }
    Component { id: familyPage; FamilyPage {} }
    Component { id: collagePage; CollagePage {} }
    Component { id: postcardPage; PostcardPage {} }

    SplitView {
        id: split
        anchors.fill: parent
        orientation: Qt.Horizontal
        // Right-to-left: SplitView does not mirror with the window (LayoutMirroring), so the sidebar (and the Windows
        // rail in its slot) is moved to the other end: it sits on the right, the page on its left. (`mirrored` is the
        // control's own: true when the window mirrors.)
        function placeSidebar() {
            const wanted = mirrored ? count - 1 : 0
            for (let i = 0; i < count; ++i) {
                if (itemAt(i) === sidebarSlot && i !== wanted) {
                    moveItem(i, wanted)
                    break
                }
            }
        }
        Component.onCompleted: placeSidebar()
        onMirroredChanged: placeSidebar()

        handle: Rectangle {
            implicitWidth: 1
            color: Theme.separator
        }

        Item {
            id: sidebarSlot
            visible: AppWindow.sidebarVisible && (!root.sidebarCollapsed || Theme.isWindows)
            SplitView.preferredWidth: Theme.sidebarWidth
            SplitView.minimumWidth: root.railShown ? rail.implicitWidth : 190
            SplitView.maximumWidth: root.railShown ? rail.implicitWidth : 380

            // One sidebar: in the row, or in the drawer over the page while the window is narrow.
            Sidebar {
                id: sidebar
                parent: root.sidebarCollapsed ? drawerHost : sidebarSlot
                anchors.fill: parent
                onNavigateRequested: (target, args) => {
                    root.navigate(target, args)
                    if (target !== "search" || args.submit) // typing in the search field keeps it open
                        sidebarDrawer.close()
                }
            }

            // Windows: the icons of the sidebar's first rows; the button at the top opens the whole sidebar.
            Rectangle {
                id: rail
                anchors.fill: parent
                visible: root.railShown
                implicitWidth: 48
                color: Theme.sidebarBackground
                clip: true
                Accessible.role: Accessible.List
                Accessible.name: qsTr("Navigation")
                ColumnLayout {
                    anchors.fill: parent
                    anchors.topMargin: Theme.spacingM
                    anchors.bottomMargin: Theme.spacingM
                    spacing: 2
                    RailButton {
                        text: qsTr("Open Navigation")
                        iconId: "menu"
                        onClicked: root.toggleSidebarOverlay()
                    }
                    RailButton {
                        text: qsTr("Search")
                        iconId: "search"
                        selected: sidebar.highlight === "search"
                        onClicked: root.focusSearch()
                    }
                    Repeater {
                        model: root.railShown ? sidebar.layout.pinnedRows.concat(["albums"]) : []
                        delegate: RailButton {
                            required property string modelData
                            visible: sidebar.rowAvailable(modelData) && !(modelData === "albums" && sidebar.layout.isHidden("albums"))
                            text: sidebar.rowSpecs[modelData].text
                            iconId: sidebar.rowSpecs[modelData].icon
                            selected: sidebar.highlight === modelData
                            onClicked: root.navigate(modelData, {})
                        }
                    }
                    Item { Layout.fillHeight: true }
                    RailButton {
                        text: App.session ? qsTr("Account: %1 on %2").arg(App.session.displayName).arg(App.session.host) : qsTr("Account")
                        iconId: "people"
                        onClicked: root.toggleSidebarOverlay()
                    }
                }
            }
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
                NumberAnimation { property: "x"; from: split.mirrored ? -Motion.pushDistance : Motion.pushDistance; to: 0; duration: Motion.normal; easing.type: Motion.enterEasing }
            }
            pushExit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Motion.fast > 0 ? Motion.fast : 100 } }
            popEnter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Motion.fade; easing.type: Motion.enterEasing } }
            popExit: Transition {
                NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Motion.fast > 0 ? Motion.fast : 100 }
                NumberAnimation { property: "x"; from: 0; to: split.mirrored ? -Motion.pushDistance : Motion.pushDistance; duration: Motion.normal; easing.type: Motion.exitEasing }
            }
            replaceEnter: Transition {
                NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Motion.fade; easing.type: Motion.enterEasing }
                NumberAnimation { property: "y"; from: Theme.isWindows ? Motion.pushDistance / 2 : 0; to: 0; duration: Motion.normal; easing.type: Motion.enterEasing }
            }
            replaceExit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Motion.fast > 0 ? Motion.fast : 100 } }
            onCurrentItemChanged: {
                AppWindow.activeGrid = currentItem && currentItem.grid ? currentItem.grid : null
                // Back at the first page of the stack: its row is the current one again (a memory opened from the
                // Library had left "Memories" marked).
                if (depth === 1 && root.hasRoute(root.destination))
                    sidebar.highlight = root.highlightFor(root.destination, root.params)
                // d8-quality: the page is a named page for screen readers (Orca said "page tab" without a name).
                const page = currentItem
                if (page && page.Accessible && !page.Accessible.name)
                    page.Accessible.name = page.title || (sidebar.rowSpecs[root.destination] || {}).text || ""
            }
        }
    }

    Drawer {
        id: sidebarDrawer
        edge: Application.layoutDirection === Qt.RightToLeft ? Qt.RightEdge : Qt.LeftEdge
        width: Math.min(Theme.sidebarWidth + 20, root.width - 64)
        height: root.height
        padding: 0
        modal: true
        dragMargin: 0 // opened by its button, not by a drag from the window's edge (the grid selects by dragging)
        interactive: root.sidebarCollapsed
        onAboutToShow: y = root.mapToItem(null, 0, 0).y // below a menu bar
        enter: Transition { NumberAnimation { property: "position"; to: 1; duration: Motion.normal; easing.type: Motion.enterEasing } }
        exit: Transition { NumberAnimation { property: "position"; to: 0; duration: Motion.normal; easing.type: Motion.exitEasing } }
        background: Rectangle { color: Theme.sidebarBackground }
        Item {
            id: drawerHost
            anchors.fill: parent
        }
    }

    /// One icon of the Windows rail: named by its tooltip (hover and keyboard focus) and to screen readers.
    component RailButton: AbstractButton {
        id: railButton
        property string iconId
        property bool selected: false
        Layout.fillWidth: true
        implicitHeight: Theme.sidebarRowHeight + 4
        focusPolicy: Qt.TabFocus
        hoverEnabled: true
        Accessible.role: Accessible.ListItem
        Accessible.name: text
        Accessible.selected: selected
        Accessible.onPressAction: clicked()
        ToolTip.visible: (hovered || visualFocus) && text.length > 0
        ToolTip.delay: 600
        ToolTip.text: text
        background: Item {
            Rectangle {
                anchors.fill: parent
                anchors.leftMargin: Theme.spacingXs
                anchors.rightMargin: Theme.spacingXs
                radius: Theme.radius
                color: railButton.selected ? Theme.selectionFill
                       : railButton.hovered || railButton.visualFocus ? Qt.rgba(Theme.text.r, Theme.text.g, Theme.text.b, 0.04) : "transparent"
                border.width: railButton.visualFocus ? 2 : 0
                border.color: Theme.accent
            }
            Rectangle {
                visible: railButton.selected
                width: 3
                height: 16
                radius: 1.5
                x: 4
                anchors.verticalCenter: parent.verticalCenter
                color: Theme.accent
            }
        }
        contentItem: Item {
            Icon { anchors.centerIn: parent; iconId: railButton.iconId; size: 17; color: Theme.text }
        }
    }

    // Insights reads the camera data of the library from the server; it used to start only when its page was opened
    // ("Reading camera data: 51 of 482"). Now it starts by itself once the library is synced and the app has been
    // quiet for a while, on a connection that is not metered — so the page is usually ready. An InsightsModel starts
    // the reading; it goes on for the session without the model.
    Timer {
        id: insightsIdle
        interval: 20000
        running: !!App.session && !App.session.syncing && !App.session.signedOut && !TransferLimits.metered
                 && !AppWindow.viewerActive && !root.insightsStarted
        onTriggered: {
            root.insightsStarted = true
            insightsReader.active = true
        }
    }
    property bool insightsStarted: false
    Loader {
        id: insightsReader
        active: false
        sourceComponent: InsightsModel { session: App.session }
        onLoaded: Qt.callLater(() => insightsReader.active = false) // the reading goes on without the model
    }
    Connections {
        target: App
        function onSessionChanged() { root.insightsStarted = false } // another account: after its sync
    }

    Component.onCompleted: {
        // Automation: `page <command>` is answered by the page in front (its automation() function).
        AutomationRegistry.register({
            "page": argument => pages.currentItem && pages.currentItem.automation
                                ? String(pages.currentItem.automation(argument)) : "no page automation"
        })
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
        enabled: pages.depth > 1 && !AppWindow.viewerActive
        onActivated: pages.pop()
    }
    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.BackButton
        onClicked: if (pages.depth > 1) pages.pop()
        z: -1
    }

    readonly property alias stack: pages
    /// The sidebar's place in the window's row (the automation's `layout`).
    readonly property alias sidebarSlot: sidebarSlot
}
