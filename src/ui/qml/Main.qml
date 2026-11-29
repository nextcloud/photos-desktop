// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtCore
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import Nextcloud.Photos
import Nextcloud.Photos.Core

ApplicationWindow {
    id: window

    width: 1280
    height: 820
    minimumWidth: 720
    minimumHeight: 480
    visible: !startMinimized && !GuestMode.active // delight-a: Guest Mode shows its own window
    title: viewer.active && viewer.item ? viewer.item.title + " – " + qsTr("Nextcloud Photos") : qsTr("Nextcloud Photos")
    color: windowChrome.radius > 0 ? "transparent" : Theme.contentBackground
    // linux-polish: GNOME draws its title bar in the app (client-side decorations, SPEC §6.2): the page headers are
    // the header bar; CsdWindowChrome resizes and rounds the frameless window.
    flags: Csd.enabled ? (Qt.Window | Qt.FramelessWindowHint) : Qt.Window
    CsdWindowChrome { id: windowChrome }
    CsdTitleBar {
        anchors.left: parent.left
        anchors.right: parent.right
        z: 1000
        visible: active && !App.session // sign-in; the lock screen has its own
    }

    /// The grid of the page in front (commands act on its selection).
    property var activeGrid: null
    property var mainView: contentLoader.item && App.session ? contentLoader.item : null

    // MARK: Commands, shared by menus, toolbars and shortcuts (SPEC §6.4).
    readonly property alias commands: commandSet
    QtObject {
        id: commandSet
        readonly property Action newAlbum: Action {
            text: qsTr("New Album…")
            icon.name: Theme.iconName("add")
            icon.source: Theme.iconSource("add")
            shortcut: StandardKey.New
            enabled: !!App.session
            onTriggered: newAlbumDialog.open()
        }
        // Manual upload (SPEC §7.17; feat/qt-upload): File › Upload Photos… (Ctrl+U), Upload Folder….
        readonly property Action upload: Action {
            text: qsTr("Upload Photos…")
            icon.name: Theme.iconName("upload")
            icon.source: Theme.iconSource("upload")
            shortcut: "Ctrl+U"
            enabled: !!App.session && !App.session.signedOut
            onTriggered: uploadController.chooseFiles()
        }
        readonly property Action uploadFolder: Action {
            text: qsTr("Upload Folder…")
            shortcut: Theme.isMac ? "Shift+Ctrl+U" : "Ctrl+Shift+U"
            enabled: !!App.session && !App.session.signedOut
            onTriggered: uploadController.chooseFolder()
        }
        readonly property Action exportSelection: Action {
            text: qsTr("Export…")
            icon.name: Theme.iconName("download")
            icon.source: Theme.iconSource("download")
            shortcut: "Ctrl+Shift+E"
            enabled: window.selectionCount > 0
            onTriggered: exportDialog.open()
        }
        readonly property Action selectAll: Action {
            text: qsTr("Select All")
            shortcut: StandardKey.SelectAll
            enabled: !!window.activeGrid && !viewer.active
            onTriggered: window.activeGrid.selectAll()
        }
        readonly property Action deselectAll: Action {
            text: qsTr("Deselect All")
            shortcut: StandardKey.Deselect
            enabled: window.selectionCount > 0
            onTriggered: window.activeGrid.clearSelection()
        }
        readonly property Action favorite: Action {
            text: window.selectionAllFavorite ? qsTr("Remove from Favorites") : qsTr("Add to Favorites")
            icon.name: Theme.iconName(window.selectionAllFavorite ? "favorite-filled" : "favorite")
            icon.source: Theme.iconSource(window.selectionAllFavorite ? "favorite-filled" : "favorite")
            shortcut: Theme.isMac ? "Ctrl+." : "Ctrl+D"
            enabled: window.selectionCount > 0 || viewer.active
            onTriggered: {
                if (viewer.active) {
                    viewer.item.toggleFavorite()
                } else {
                    App.session.setFavorite(window.activeGrid.selectedFileIds(), !window.selectionAllFavorite)
                }
            }
        }
        readonly property Action remove: Action {
            text: window.selectionCount > 1 ? qsTr("Delete %n Items…", "", window.selectionCount) : qsTr("Delete…")
            icon.name: Theme.iconName("trash")
            icon.source: Theme.iconSource("trash")
            enabled: window.selectionCount > 0 || viewer.active
            onTriggered: window.confirmDelete(viewer.active ? [viewer.item.currentFileId] : window.activeGrid.selectedFileIds())
        }
        readonly property Action info: Action {
            text: qsTr("Show Info")
            icon.name: Theme.iconName("info")
            icon.source: Theme.iconSource("info")
            shortcut: Theme.isWindows ? "Alt+Return" : "Ctrl+I"
            checkable: true
            checked: window.infoVisible
            onTriggered: window.infoVisible = !window.infoVisible
        }
        readonly property Action zoomIn: Action {
            text: qsTr("Zoom In")
            icon.name: Theme.iconName("zoom-in")
            icon.source: Theme.iconSource("zoom-in")
            shortcut: StandardKey.ZoomIn
            enabled: !!window.activeGrid && !viewer.active
            onTriggered: window.activeGrid.zoomIn()
        }
        readonly property Action zoomOut: Action {
            text: qsTr("Zoom Out")
            icon.name: Theme.iconName("zoom-out")
            icon.source: Theme.iconSource("zoom-out")
            shortcut: StandardKey.ZoomOut
            enabled: !!window.activeGrid && !viewer.active
            onTriggered: window.activeGrid.zoomOut()
        }
        readonly property Action squareTiles: Action {
            text: qsTr("Square Tiles")
            checkable: true
            checked: appSettings.squareTiles
            shortcut: Theme.isMac ? "Alt+Ctrl+S" : "Ctrl+Alt+S"
            onTriggered: appSettings.squareTiles = !appSettings.squareTiles
        }
        readonly property Action toggleSidebar: Action {
            text: window.sidebarVisible ? qsTr("Hide Sidebar") : qsTr("Show Sidebar")
            icon.name: Theme.iconName("sidebar")
            icon.source: Theme.iconSource("sidebar")
            shortcut: Theme.isMac ? "Meta+Ctrl+S" : "F9"
            onTriggered: window.sidebarVisible = !window.sidebarVisible
        }
        readonly property Action syncNow: Action {
            text: qsTr("Sync Now")
            icon.name: Theme.iconName("sync")
            icon.source: Theme.iconSource("sync")
            // delight-a: F5 is the photo frame (SPEC §8.8); Sync Now takes Ctrl+Shift+R as on the Mac.
            shortcut: Theme.isMac ? "Shift+Ctrl+R" : "Ctrl+Shift+R"
            enabled: !!App.session
            onTriggered: App.session.syncNow()
        }
        readonly property Action search: Action {
            text: qsTr("Search")
            icon.name: Theme.iconName("search")
            icon.source: Theme.iconSource("search")
            shortcut: StandardKey.Find
            enabled: !!App.session
            onTriggered: window.mainView && window.mainView.focusSearch()
        }
        readonly property Action settings: Action {
            text: Theme.isGnome ? qsTr("Preferences") : Theme.isKde ? qsTr("Configure Nextcloud Photos…") : qsTr("Settings")
            icon.name: Theme.iconName("settings")
            icon.source: Theme.iconSource("settings")
            shortcut: Theme.isKde ? "Ctrl+Shift+," : "Ctrl+,"
            onTriggered: window.openSettings()
        }
        readonly property Action about: Action {
            text: qsTr("About Nextcloud Photos")
            onTriggered: aboutDialog.open()
        }
        // linux-polish: KDE's Settings › Show Menubar (Ctrl+M); without it the commands are in the toolbar's menu button.
        readonly property Action toggleMenuBar: Action {
            text: qsTr("Show Menubar")
            checkable: true
            checked: menuBarSettings.showMenuBar
            shortcut: "Ctrl+M"
            enabled: Theme.isKde
            onTriggered: menuBarSettings.showMenuBar = !menuBarSettings.showMenuBar
        }
        readonly property Action fullScreen: Action {
            text: window.visibility === Window.FullScreen ? qsTr("Exit Full Screen") : qsTr("Enter Full Screen")
            shortcut: StandardKey.FullScreen
            onTriggered: window.visibility = window.visibility === Window.FullScreen ? Window.Windowed : Window.FullScreen
        }
        readonly property Action quit: Action {
            text: Theme.isWindows ? qsTr("Exit") : qsTr("Quit")
            shortcut: StandardKey.Quit
            onTriggered: Qt.quit()
        }
        readonly property Action goLibrary: Action {
            text: qsTr("Library"); shortcut: "Ctrl+1"; enabled: !!App.session
            onTriggered: window.navigate("library")
        }
        readonly property Action goPhotos: Action {
            text: qsTr("Photos"); shortcut: "Ctrl+2"; enabled: !!App.session
            onTriggered: window.navigate("library", { kind: "photos" })
        }
        readonly property Action goVideos: Action {
            text: qsTr("Videos"); shortcut: "Ctrl+3"; enabled: !!App.session
            onTriggered: window.navigate("library", { kind: "videos" })
        }
        readonly property Action goFavorites: Action {
            text: qsTr("Favorites"); shortcut: "Ctrl+4"; enabled: !!App.session
            onTriggered: window.navigate("favorites")
        }
        readonly property Action goPlaces: Action {
            text: qsTr("Places"); shortcut: "Ctrl+6"; enabled: !!App.session
            onTriggered: window.navigate("places")
        }
        readonly property Action goAlbums: Action {
            text: qsTr("Albums"); shortcut: "Ctrl+7"; enabled: !!App.session
            onTriggered: window.navigate("albums")
        }
        // Backup and device import (D3)
        readonly property Action importFromDevice: Action {
            text: qsTr("Import from Device…")
            icon.name: Theme.iconName("device")
            icon.source: Theme.iconSource("device")
            enabled: !!App.session && Backup.devices.length > 0
            onTriggered: Backup.openImport(Backup.devices[0].id)
        }
        readonly property Action backUpNow: Action {
            text: qsTr("Back Up Now")
            icon.name: Theme.iconName("upload")
            icon.source: Theme.iconSource("upload")
            enabled: Backup.enabled && Backup.accountShown && !Backup.running
            onTriggered: Backup.backUpNow()
        }
        readonly property Action goShared: Action {
            text: qsTr("Shared Albums"); shortcut: "Ctrl+8"; enabled: !!App.session
            onTriggered: window.navigate("shared")
        }
        // share-offline: public album links (SPEC §4.8, §7.6).
        readonly property Action openPublicLink: Action {
            text: qsTr("Open Public Link…")
            icon.name: Theme.iconName("link")
            icon.source: Theme.iconSource("link")
            onTriggered: linkHandler.openPublicLink("")
        }

        // MARK: Editing (D5)
        readonly property Action editPhoto: Action {
            text: qsTr("Edit")
            icon.name: Theme.iconName("edit")
            icon.source: Theme.iconSource("edit")
            enabled: !editorLoader.active && window.editTargets.length === 1
            onTriggered: window.openEditor(window.editTargets[0])
        }
        readonly property Action rotateRight: Action {
            text: qsTr("Rotate Right")
            icon.name: Theme.iconName("rotate")
            icon.source: Theme.iconSource("rotate")
            shortcut: "Ctrl+R"
            enabled: window.editTargets.length > 0
            onTriggered: editorLoader.active ? editorLoader.item.model.rotate(true) : App.session.edits.rotate(window.editTargets, true)
        }
        readonly property Action rotateLeft: Action {
            text: qsTr("Rotate Left")
            icon.name: Theme.iconName("rotate-left")
            icon.source: Theme.iconSource("rotate-left")
            shortcut: "Ctrl+Alt+R"
            enabled: window.editTargets.length > 0
            onTriggered: editorLoader.active ? editorLoader.item.model.rotate(false) : App.session.edits.rotate(window.editTargets, false)
        }
        readonly property Action copyEdits: Action {
            text: qsTr("Copy Edits")
            shortcut: "Ctrl+Shift+C"
            enabled: editorLoader.active || (window.editTargets.length === 1 && window.editsRevision >= 0
                                             && App.session.edits.hasLook(window.editTargets[0]))
            onTriggered: editorLoader.active ? editorLoader.item.model.copyEdits() : App.session.edits.copyEdits(window.editTargets[0])
        }
        readonly property Action pasteEdits: Action {
            text: qsTr("Paste Edits")
            shortcut: "Ctrl+Shift+V"
            enabled: !!App.session && !!App.session.edits && App.session.edits.canPaste && window.editTargets.length > 0
            onTriggered: editorLoader.active ? editorLoader.item.model.pasteEdits() : App.session.edits.pasteEdits(window.editTargets)
        }
        // edit2: a preset's look on the selected photos, with progress.
        readonly property Action applyPreset: Action {
            text: qsTr("Apply Preset…")
            enabled: !editorLoader.active && window.editTargets.length > 0 && !!App.session && !!App.session.edits
            onTriggered: editBatchDialog.openFor(window.editTargets.slice())
        }
        readonly property Action revertEdits: Action {
            text: qsTr("Revert to Original")
            enabled: !editorLoader.active && window.editsRevision >= 0 && window.editTargets.some(id => App.session.edits.hasEdit(id))
            onTriggered: window.editTargets.forEach(id => App.session.edits.revert(id))
        }

        // Discover: memories, command palette, app lock (SPEC §6.3, §7.12, §10).
        readonly property Action goMemories: Action {
            text: qsTr("Memories"); shortcut: "Ctrl+5"; enabled: !!App.session
            onTriggered: window.navigate("memories")
        }
        readonly property Action commandPalette: Action {
            text: Theme.isMac ? qsTr("Quick Actions…") : qsTr("Command Palette…")
            icon.name: Theme.iconName("search")
            icon.source: Theme.iconSource("search")
            shortcut: "Ctrl+K"
            enabled: !!App.session && !AppLock.locked
            onTriggered: discover.commandPalette.openWith("")
        }
        // delight-a: photo frame, Add from Phone, Guest Mode (SPEC §8.8, §8.9, §16.8).
        readonly property Action photoFrame: Action {
            text: qsTr("Photo Frame")
            icon.name: Theme.iconName("slideshow")
            icon.source: Theme.iconSource("slideshow")
            shortcut: "F5"
            enabled: !!App.session && !AppLock.locked
            onTriggered: ambient.openFrameForPage(window.mainView ? window.mainView.stack.currentItem : null)
        }
        readonly property Action addFromPhone: Action {
            text: qsTr("Add from Phone…")
            icon.name: Theme.iconName("phone")
            icon.source: Theme.iconSource("phone")
            enabled: !!App.session && !App.session.signedOut && !!App.session.features.publicLinks
            onTriggered: {
                const page = window.mainView ? window.mainView.stack.currentItem : null
                const own = page && page.albumId && page.albumId.length > 0 && page.album && !page.album.isShared
                ambient.openPhoneUpload(own ? page.albumId : "", own ? (page.album.title || "") : "")
            }
        }
        readonly property Action guestMode: Action {
            text: qsTr("Guest Mode…")
            icon.name: Theme.iconName("guest")
            icon.source: Theme.iconSource("guest")
            enabled: !!App.session && !AppLock.locked && !GuestMode.active
            onTriggered: ambient.startGuestFor(window.mainView ? window.mainView.stack.currentItem : null)
        }
        // organize: Import Library…, smart album builder, batch fixes, GPX geotagging (SPEC §15.7, §16.4).
        readonly property Action importLibrary: Action {
            text: qsTr("Import Library…")
            icon.name: Theme.iconName("import-library")
            icon.source: Theme.iconSource("import-library")
            enabled: !!App.session
            onTriggered: organize.openImport()
        }
        readonly property Action newSmartAlbum: Action {
            text: qsTr("New Smart Album…")
            icon.name: Theme.iconName("smart-album")
            icon.source: Theme.iconSource("smart-album")
            enabled: !!App.session
            onTriggered: organize.newSmartAlbum()
        }
        readonly property Action renameSelection: Action {
            text: qsTr("Rename…")
            icon.name: Theme.iconName("rename")
            icon.source: Theme.iconSource("rename")
            enabled: !!App.session && window.selectionCount > 0 && !viewer.active
            onTriggered: organize.rename(window.activeGrid.selectedFileIds())
        }
        readonly property Action locationFromPhoto: Action {
            text: qsTr("Set Location from Photo…")
            enabled: !!App.session && window.selectionCount > 0 && !viewer.active
            onTriggered: organize.placeFromPhoto(window.activeGrid.selectedFileIds())
        }
        readonly property Action geotagFromTrack: Action {
            text: qsTr("Geotag from GPS Track…")
            icon.name: Theme.iconName("route")
            icon.source: Theme.iconSource("route")
            enabled: !!App.session
            onTriggered: organize.geotag(window.activeGrid && !viewer.active ? window.activeGrid.selectedFileIds() : [])
        }
        readonly property Action lockNow: Action {
            text: qsTr("Lock Now")
            icon.name: Theme.iconName("lock")
            icon.source: Theme.iconSource("lock")
            enabled: AppLock.enabled && !AppLock.locked
            onTriggered: AppLock.lockNow()
        }

        // photographer: culling, compare, similar photos, Insights (Apple §15.2, §15.5, §16.5; CullServices.qml).
        readonly property Action cullingView: cullServices.cullingViewAction
        readonly property Action compare: cullServices.compareAction
        readonly property Action showSimilar: cullServices.showSimilarAction
        readonly property Action undoRating: cullServices.undoAction
        readonly property Action autoAdvance: cullServices.autoAdvanceAction
        readonly property Action deleteRejected: cullServices.deleteRejectedAction
        readonly property Action goInsights: cullServices.insightsAction
        // MARK: delight-b — collages, postcards, stickers, then and now, travel (SPEC §15.6, §15.8.2, §15.8.3, §16.7)
        readonly property Action createCollage: Action {
            text: qsTr("Create Collage…")
            icon.name: Theme.iconName("collage")
            icon.source: Theme.iconSource("collage")
            enabled: !!App.session && window.delightPhotoTargets.length > 0
            onTriggered: window.openDelightPage("CollagePage.qml", { fileIds: window.delightPhotoTargets })
        }
        readonly property Action sendPostcard: Action {
            text: Theme.isMac ? qsTr("Send as Postcard…") : qsTr("Send as postcard…")
            icon.name: Theme.iconName("postcard")
            icon.source: Theme.iconSource("postcard")
            enabled: !!App.session && window.delightPhotoTargets.length === 1
            onTriggered: window.openDelightPage("PostcardPage.qml", { fileId: window.delightPhotoTargets[0] })
        }
        readonly property Action makeSticker: Action {
            text: qsTr("Make Sticker…")
            icon.name: Theme.iconName("sticker")
            icon.source: Theme.iconSource("sticker")
            enabled: !!App.session && window.delightPhotoTargets.length === 1
            onTriggered: window.openDelightPage("StickerBookPage.qml", { cutFileId: window.delightPhotoTargets[0] })
        }
    }

    // delight-b: the photos the collage, postcard and sticker commands act on (the viewer's photo or the selection).
    readonly property var delightPhotoTargets: {
        if (!App.session)
            return []
        if (viewer.active && viewer.item)
            return viewer.item.currentFileId && !viewer.item.isVideo ? [viewer.item.currentFileId] : []
        if (!activeGrid || selectionCount === 0 || !activeGrid.model)
            return []
        const result = []
        const indices = activeGrid.selectedIndices()
        for (let i = 0; i < indices.length; ++i) {
            const entry = activeGrid.model.get(indices[i])
            if (!entry.isVideo)
                result.push(entry.fileId)
        }
        return result
    }
    /// delight-b: opens one of its pages on top of the current one (Back returns), closing the viewer first.
    function openDelightPage(file, args) {
        if (!mainView)
            return null
        closeViewer()
        const component = Qt.createComponent(file)
        if (component.status === Component.Error) {
            console.warn(component.errorString())
            return null
        }
        return mainView.stack.push(component, args || {})
    }
    // delight-b: the weekly prompt's reminder while the app runs (SPEC §16.7.3).
    PromptModel {
        session: App.session
        remindersHere: true
        onOpenRequested: { window.show(); window.raise(); window.requestActivate(); window.navigate("prompts") }
    }

    // Editing (D5): the photos edit commands act on (the editor's, the viewer's, or the grid's selection; photos only).
    readonly property int editsRevision: App.session && App.session.edits ? App.session.edits.revision : -1
    readonly property var editTargets: {
        if (!App.session || !App.session.edits)
            return []
        if (editorLoader.active)
            return [editorLoader.fileId]
        if (viewer.active && viewer.item)
            return viewer.item.currentFileId && !viewer.item.isVideo ? [viewer.item.currentFileId] : []
        if (!activeGrid || selectionCount === 0 || !activeGrid.model)
            return []
        const result = []
        const indices = activeGrid.selectedIndices()
        for (let i = 0; i < indices.length; ++i) {
            const entry = activeGrid.model.get(indices[i])
            if (!entry.isVideo)
                result.push(entry.fileId)
        }
        return result
    }
    function openEditor(fileId) {
        if (!fileId || !App.session)
            return
        const details = App.session.item(fileId)
        if (details.isVideo)
            return
        editorLoader.fileId = fileId
        editorLoader.title = details.name || ""
        editorLoader.active = true
    }

    // Selection facts for the commands.
    property int selectionCount: activeGrid ? activeGrid.selectionCount : 0
    property bool selectionAllFavorite: {
        modelRevision // linux-polish: re-evaluated when the items change (a second toggle did nothing before)
        if (!activeGrid || selectionCount === 0 || !activeGrid.model)
            return false
        const indices = activeGrid.selectedIndices()
        for (let i = 0; i < indices.length; ++i) {
            if (!activeGrid.model.get(indices[i]).isFavorite)
                return false
        }
        return true
    }
    property int modelRevision: 0
    Connections {
        target: window.activeGrid ? window.activeGrid.model : null
        ignoreUnknownSignals: true
        function onDataChanged() { window.modelRevision++ }
        function onModelReset() { window.modelRevision++ }
        function onLayoutChanged() { window.modelRevision++ }
    }
    property bool infoVisible: false
    readonly property bool viewerActive: viewer.active
    readonly property var cull: cullServices // photographer
    property bool sidebarVisible: true

    QtObject {
        id: appSettings
        property bool squareTiles: true
        property int zoomLevel: 3
    }

    menuBar: menuBarShown ? menuBarItem : null
    AppMenuBar {
        id: menuBarItem
        commands: commandSet
        visible: window.menuBarShown
    }
    // linux-polish: KDE apps can hide their menu bar (Ctrl+M), remembered across starts.
    readonly property bool menuBarShown: Theme.usesMenuBar && !!App.session && (!Theme.isKde || menuBarSettings.showMenuBar)
    Settings {
        id: menuBarSettings
        category: "window"
        property bool showMenuBar: true
    }

    function navigate(destination, params) {
        if (mainView)
            mainView.navigate(destination, params || {})
    }

    function openViewer(model, index) {
        viewer.model = model
        viewer.startIndex = index
        viewer.active = true
        viewerZoom.zoom(true, model, index) // d8-quality
    }

    function closeViewer() {
        viewer.active = false
    }

    // d8-quality: the photo zooms out of its tile into the viewer and back (Apple §17.1.4, §17.4); a fade with Reduce
    // Motion or when the photo has no tile on screen.
    MotionViewerZoom {
        id: viewerZoom
        anchors.fill: parent
        z: 10.5
        stageColor: AmbientLook.backdrop("")
        function tileRect(model, index) {
            const grid = window.activeGrid
            if (!grid || grid.model !== model || index < 0)
                return Qt.rect(0, 0, 0, 0)
            const r = grid.itemRect(index)
            if (r.width <= 0 || r.y + r.height < 0 || r.y > grid.height)
                return Qt.rect(0, 0, 0, 0)
            const p = grid.mapToItem(viewerZoom, r.x, r.y)
            return Qt.rect(p.x, p.y, r.width, r.height)
        }
        function zoom(opening, model, index) {
            if (!model || !model.get)
                return
            const item = model.get(index)
            const aspect = item.width > 0 && item.height > 0 ? item.width / item.height : 1
            const source = model.previewSource ? model.previewSource(index, 1024) : ""
            if (opening)
                open(tileRect(model, index), source, aspect)
            else
                close(tileRect(model, index), source, aspect)
        }
    }

    function openSettings() {
        settingsWindow.active = true
        if (settingsWindow.item) {
            settingsWindow.item.show()
            settingsWindow.item.raise()
            settingsWindow.item.requestActivate()
        }
    }

    function showMessage(text, actionText, handler) {
        banner.show(text, actionText, handler)
    }

    // Discover: "Tags…" for a selection.
    function openTags(fileIds) {
        if (fileIds.length > 0)
            tagsDialog.openFor(fileIds)
    }
    TagsDialog {
        id: tagsDialog
    }

    /// Settings at a page by name (D3: "backup").
    function openSettingsPage(name) {
        openSettings()
        if (settingsWindow.item)
            settingsWindow.item.page = name
    }

    function confirmDelete(fileIds) {
        deleteDialog.fileIds = fileIds
        deleteDialog.open()
    }

    /// Automation for screenshots and UI smoke tests (see main.cpp; debug builds or NCP_AUTOMATION=1).
    function automation(name, argument) {
        switch (name) {
        case "navigate": {
            const parts = argument.split(" ")
            const args = {}
            if (parts.length > 1)
                args[parts[0] === "album" ? "albumId" : parts[0] === "place" ? "name" : parts[0] === "smartAlbum" ? "smartAlbumId"
                     : parts[0] === "search" ? "text" : "kind"] = parts.slice(1).join(" ")
            navigate(parts[0], args)
            return "navigated"
        }
        case "viewer":
            if (activeGrid && activeGrid.model) {
                openViewer(activeGrid.model, parseInt(argument) || 0)
                return "opened"
            }
            return "no grid"
        case "close-viewer": closeViewer(); return "closed"
        case "info": infoVisible = !infoVisible; return String(infoVisible)
        case "select": if (activeGrid) activeGrid.selectIndex(parseInt(argument) || 0); return String(window.selectionCount)
        case "select-all": if (activeGrid) activeGrid.selectAll(); return String(window.selectionCount)
        case "zoom-in": if (activeGrid) activeGrid.zoomIn(); return activeGrid ? String(activeGrid.zoomLevel) : ""
        case "zoom-out": if (activeGrid) activeGrid.zoomOut(); return activeGrid ? String(activeGrid.zoomLevel) : ""
        case "scroll": if (activeGrid) activeGrid.scrollToFraction(parseFloat(argument) || 0); return "scrolled"
        case "settings": if (argument) openSettingsPage(argument); else openSettings(); return "opened"
        case "resize": { const wh = argument.split("x"); width = parseInt(wh[0]); height = parseInt(wh[1]); return "resized" }
        case "geometry": {
            if (!activeGrid)
                return "no grid"
            const p = activeGrid.mapToItem(null, 0, 0)
            return JSON.stringify({ x: p.x, y: p.y, w: activeGrid.width, h: activeGrid.height, columns: activeGrid.columns,
                                    window: [width, height] })
        }
        // Manual upload and the local viewer (feat/qt-upload).
        case "upload": return String(uploadController.uploadUrls(argument.split("|"), uploadController.currentAlbumId()))
        case "upload-album": { const parts = argument.split("|"); return String(Uploads.uploadToAlbumNamed(parts.slice(1), parts[0])) }
        case "transfers": uploadController.showTransfers(null); return JSON.stringify({ count: Uploads.count, running: Uploads.running, summary: Uploads.summary })
        case "open-local": uploadController.openLocal([argument]); return "opened"
        // win-shell: the local viewer's Live/rotate/Show in Library (`local state|live|rotate right|…`) and what a drag of
        // the selection (or the viewer's photo) carries (`drag-data [virtual|files]`; SPEC §8.5, §8.7).
        case "local": { const v = uploadController.localViewerItem(); return v ? v.automation(argument) : "no local viewer" }
        case "upload-request": return JSON.stringify({ pending: UploadRouter.pendingCount, dialog: uploadController.uploadDialogRequest() })
        case "drag-data": {
            const ids = viewer.active ? [viewer.item.currentFileId] : (activeGrid ? activeGrid.selectedFileIds() : [])
            return JSON.stringify(PhotoDrag.describe(App.session, ids, argument))
        }
        // capture: upload dialog, folder browser, backup in the Library, free up space (`capture <command> [argument]`).
        case "capture": return uploadController.captureAutomation(argument)
        case "close-local": uploadController.closeLocal(); return "closed"
        case "cancel-uploads": Uploads.cancelAll(); return "cancelled"
        case "retry-uploads": Uploads.retryFailed(); for (let i = 0; i < Uploads.count; ++i) Uploads.retry(i); return "retried"
        case "local-info": uploadController.toggleLocalInfo(); return "toggled"
        // Backup and device import (D3)
        case "backup-settings": openSettingsPage("backup"); return "opened"
        case "import": {
            if (Backup.devices.length === 0)
                return "no device"
            Backup.openImport(Backup.devices[0].id)
            return "opening " + Backup.devices[0].label
        }
        case "backup-state":
            return JSON.stringify({ enabled: Backup.enabled, phase: Backup.phase, state: Backup.stateText,
                                    summary: Backup.summaryText, detail: Backup.detailText, counts: Backup.counts,
                                    alreadyOnServer: Backup.alreadyOnServer, willUpload: Backup.willUpload,
                                    devices: Backup.devices, importNew: Backup.importNewCount, importTotal: Backup.importTotalCount,
                                    importProgress: Backup.importProgressText, importRunning: Backup.importRunning })
        case "backup-enable": Backup.setEnabled(argument !== "off"); return String(Backup.enabled)
        case "backup-add-source": return Backup.addSource(App.fileUrl(argument)) || "added"
        case "backup-remove-source": Backup.removeSource(argument); return "removed"
        case "backup-option": {
            const key = argument.split("=")[0]
            const value = argument.split("=").slice(1).join("=")
            Backup.setOption(key, value === "true" ? true : value === "false" ? false : value)
            return "set"
        }
        case "backup-pause": Backup.pauseFor(parseInt(argument) || 60); return Backup.pauseReason
        case "backup-resume": Backup.resume(); return "resumed"
        case "close-window": Qt.callLater(window.close); return "closing"
        case "backup-confirm": Backup.confirmFirstRun(); return "confirmed"
        case "backup-now": Backup.backUpNow(); return "started"
        case "import-start": {
            const parts = argument.split("|")
            Backup.startImport(parts[0] || "", parts[1] || "", parts[2] === "delete", "")
            return "importing"
        }
        // share-offline: links, sharing, offline files.
        case "open": return linkHandler.open(argument) ? "handled" : "not a link"
        case "share":
            if (mainView && mainView.stack.currentItem && mainView.stack.currentItem.openShareDialog) {
                mainView.stack.currentItem.openShareDialog()
                return "opened"
            }
            return "no album"
        case "share-with": {
            // "<albumId>|<user>|link": the user and a public link as collaborators (through the outbox).
            const parts = argument.split("|")
            const list = [{ id: parts[1], label: parts[1], type: 0 }]
            if (parts[2] === "link")
                list.push({ id: "", label: "Public link", type: 3 })
            App.session.setAlbumCollaborators(parts[0], list)
            return "queued"
        }
        case "offline-album": {
            const album = App.session.album(argument)
            App.session.offline.pinAlbum(argument, album.title || argument)
            return "pinned"
        }
        case "offline-selection": App.session.offline.pinSelection(activeGrid.selectedFileIds()); return "pinned"
        case "offline-state":
            return JSON.stringify({ pinned: App.session.offline.pinned, files: App.session.offline.fileCount,
                                    bytes: App.session.offline.totalBytes, status: App.session.offline.statusText })
        case "local-copy": return App.session.localCopy(parseInt(argument))
        case "public-state": {
            const w = linkHandler.publicWindows[linkHandler.publicWindows.length - 1]
            return w ? w.automationState() : "no window"
        }
        case "public-viewer": {
            const w = linkHandler.publicWindows[linkHandler.publicWindows.length - 1]
            if (w) w.openViewer(parseInt(argument) || 0)
            return w ? "opened" : "no window"
        }
        case "public-screenshot": {
            const w = linkHandler.publicWindows[linkHandler.publicWindows.length - 1]
            if (!w)
                return "no window"
            w.contentItem.grabToImage(result => result.saveToFile(argument))
            return "grabbing"
        }
        case "accept-dialog": {
            // The public link dialog's Open button.
            const d = linkHandler.publicLinkDialog
            if (d.opened) { d.accept(); return "accepted" }
            return "no dialog"
        }
        // Editing (D5)
        case "edit": {
            if (argument.startsWith("id:"))
                openEditor(parseInt(argument.substring(3)))
            else if (argument.length > 0 && activeGrid && activeGrid.model)
                openEditor(activeGrid.model.fileIdAt(parseInt(argument)))
            else if (editTargets.length > 0)
                openEditor(editTargets[0])
            return editorLoader.active ? String(editorLoader.fileId) : "no photo"
        }
        case "edit-tab": if (editorLoader.item) editorLoader.item.tab = parseInt(argument) || 0; return "ok"
        case "edit-set": {
            const parts = argument.split(" ")
            if (!editorLoader.item) return "no editor"
            if (parts[0] === "filter") editorLoader.item.model.filter = parts[1]
            else if (parts[0] === "aspect") editorLoader.item.model.setAspect(parts[1])
            else if (parts[0] === "auto") editorLoader.item.model.autoEnhance = parts[1] === "1"
            else if (parts[0] === "curve") {
                const m = editorLoader.item.model
                m.beginChange(); m.addCurvePoint(0, parseFloat(parts[1]), parseFloat(parts[2])); m.endChange("Curves")
            }
            else editorLoader.item.model.setValue(parts[0], parseFloat(parts[1]))
            return "ok"
        }
        case "edit-rotate": if (editorLoader.item) editorLoader.item.model.rotate(argument !== "left"); return "ok"
        case "edit-original": if (editorLoader.item) editorLoader.item.model.showOriginal = argument === "1"; return "ok"
        case "edit-undo": if (editorLoader.item) editorLoader.item.model.undo(); return "ok"
        case "edit-done": if (editorLoader.item) editorLoader.item.done(); return "ok"
        case "edit-cancel": if (editorLoader.item) editorLoader.active = false; return "ok"
        case "edit-tool": { // edit2: by name (adjust, crop, remove, presets, filters, curves, color, masks, raw, live)
            if (!editorLoader.item) return "no editor"
            const i = editorLoader.item.tools.indexOf(argument)
            if (i >= 0) editorLoader.item.tab = i
            return i >= 0 ? "ok" : "no tool"
        }
        case "edit-mask": if (editorLoader.item) editorLoader.item.model.addMask(argument); return "ok" // edit2
        case "edit-preset": if (editorLoader.item) editorLoader.item.model.applyPreset(argument); return "ok" // edit2
        case "edit-live": if (editorLoader.item) editorLoader.item.model.liveEffect = argument; return "ok" // edit2
        case "edit-remove": { // edit2: "x1,y1 x2,y2 … radius" in fractions of the shown photo
            if (!editorLoader.item) return "no editor"
            const parts = argument.split(" ")
            const m = editorLoader.item.model
            const r = parseFloat(parts[parts.length - 1])
            for (let i = 0; i < parts.length - 1; ++i) {
                const xy = parts[i].split(",")
                if (i === 0) m.beginRemoval(Qt.point(parseFloat(xy[0]), parseFloat(xy[1])), r)
                else m.extendRemoval(Qt.point(parseFloat(xy[0]), parseFloat(xy[1])))
            }
            m.endRemoval()
            return String(m.removalCount)
        }
        case "edit-save-preset": return editorLoader.item ? editorLoader.item.model.saveLookAsPreset(argument) : "no editor" // edit2
        case "presets": return JSON.stringify(App.session.edits.presets.presets) // edit2
        case "preset-delete": App.session.edits.presets.remove(argument); return "ok" // edit2
        case "apply-preset": { // edit2: "<preset id>" on the selection
            App.session.edits.presets.applyToPhotos(argument, window.editTargets)
            return String(window.editTargets.length)
        }
        case "edit-gpu": return editorLoader.item ? String(editorLoader.item.model.gpuShowing) : "no editor" // edit2
        case "edit-json": return editorLoader.item ? editorLoader.item.model.recipeJson() : App.session.edits.recipeJson(parseInt(argument))
        case "edit-revert": App.session.edits.revert(parseInt(argument)); return "ok"
        case "edit-refresh": App.session.edits.refresh(true); return "ok"
        case "edit-command": if (commandSet[argument] && commandSet[argument].enabled) { commandSet[argument].trigger(); return "triggered" } return "disabled"
        case "edit-apply": App.session.edits.applyToFile(parseInt(argument)); return "ok"
        case "edit-copy-file": App.session.edits.saveAsCopy(parseInt(argument)); return "ok"
        case "edit-restore": App.session.edits.restoreOriginal(parseInt(argument)); return "ok"
        case "edit-state": return editorLoader.item ? JSON.stringify({ ready: editorLoader.item.model.ready, history: editorLoader.item.model.history,
                                                                       modified: editorLoader.item.model.modified }) : "no editor"
        // core-finish: sync, viewer video state, diagnostics export
        case "sync": if (App.session) App.session.syncNow(); return "syncing"
        case "command": if (commands[argument]) { commands[argument].trigger(); return "triggered" } return "no such command"
        case "video": return viewer.active && viewer.item ? viewer.item.videoState() : "no viewer"
        // testdata: Live Photo motion in the viewer.
        case "viewer-gpu": return viewer.active && viewer.item ? viewer.item.gpuState() : "no viewer" // media-finish
        case "live-play": return viewer.active && viewer.item ? String(viewer.item.playLive()) : "no viewer"
        case "live-state": return viewer.active && viewer.item ? viewer.item.liveState() : "no viewer"
        case "export-diagnostics": return Diagnostics.exportTo(argument) ? "exporting" : "failed"
        case "diagnostics": return JSON.stringify({ available: Diagnostics.available, keepLog: Diagnostics.keepLog, policy: App.policy })
        case "adjust-date": adjustDate(activeGrid ? activeGrid.selectedFileIds() : []); return "opened"
        case "adjust-location": adjustLocation(activeGrid ? activeGrid.selectedFileIds() : []); return "opened"
        case "metadata": return String(metadataDialogs.automation(argument, activeGrid ? activeGrid.selectedFileIds() : []))
        case "page": {
            const current = mainView && mainView.stack.currentItem
            return current && current.automation ? String(current.automation(argument)) : "no page automation"
        }
        // Discover (memories, search, palette, app lock, notifications).
        case "palette": discover.commandPalette.openWith(argument); return "opened"
        case "open-memory": {
            const page = mainView ? mainView.stack.currentItem : null
            if (!page || !page.memoryModel)
                return "no memories page"
            page.open(page.memoryModel.get(parseInt(argument) || 0))
            return "opened"
        }
        case "close-palette": discover.commandPalette.close(); return "closed"
        case "search": navigate("search", { text: argument }); return "searching"
        case "search-submit": navigate("search", { text: argument, submit: true }); return "submitted"
        case "search-suggest": {
            const page = mainView ? mainView.stack.currentItem : null
            if (!page || !page.isSearchPage)
                return "no search page"
            page.search.addSuggestion(parseInt(argument) || 0)
            return JSON.stringify(page.search.chips.map(c => c.label))
        }
        case "search-state": {
            const page = mainView ? mainView.stack.currentItem : null
            if (!page || !page.isSearchPage)
                return "no search page"
            return JSON.stringify({ chips: page.search.chips.map(c => c.label), suggestions: page.search.suggestions.map(c => c.label),
                                    understood: page.search.understood.map(c => c.label), query: page.search.queryKey })
        }
        case "save-smart-album": {
            const page = mainView ? mainView.stack.currentItem : null
            if (!page || !page.isSearchPage)
                return "no search page"
            page.search.applyUnderstood()
            return page.search.saveSmartAlbum(argument)
        }
        case "applock": return String(AppLock.setEnabled(argument !== "off"))
        case "applock-timeout": AppLock.timeout = parseInt(argument) || 0; return String(AppLock.timeout)
        case "set-pin": AppLock.setPin(argument); return "saving"
        case "lock": AppLock.lockNow(); return String(AppLock.locked)
        case "unlock-pin": AppLock.unlockWithPin(argument); return "checking"
        case "archive-pin": AppLock.unlockArchiveWithPin(argument); return "checking"
        case "applock-state":
            return JSON.stringify({ enabled: AppLock.enabled, locked: AppLock.locked, hasPin: AppLock.hasPin,
                                    system: AppLock.systemAuthAvailable, lockout: AppLock.lockoutRemaining,
                                    archive: AppLock.archiveUnlocked, message: AppLock.message })
        case "notifications-fetch": discover.notifications.fetchNow(); return discover.notifications.mode
        case "desktop-search": return discover.desktopSearch.searchTitles(argument).join(" | ")
        // delight-a: photo of the day, wallpaper, photo frame, add from phone, look, guest mode.
        case "frame": ambient.openFrame(argument.split(" ")[0] || "favorites", argument.split(" ").slice(1).join(" "), ""); return "opened"
        case "frame-page": commands.photoFrame.trigger(); return ambient.frameOpen ? "opened" : "closed"
        case "frame-state": return ambient.frameWindow ? ambient.frameWindow.automationState() : "no frame"
        case "frame-close": ambient.closeFrame(); return "closed"
        case "frame-screenshot":
            if (!ambient.frameWindow)
                return "no frame"
            ambient.frameWindow.contentItem.grabToImage(result => result.saveToFile(argument))
            return "grabbing"
        case "wallpaper": {
            const parts = argument.split(" ")
            if (parts[0] === "on") AmbientWallpaper.enabled = true
            else if (parts[0] === "off") AmbientWallpaper.enabled = false
            else if (parts[0] === "next") AmbientWallpaper.nextPicture()
            else if (parts[0] === "source") AmbientWallpaper.setSource(parts[1], parts.slice(2).join(" "), parts.slice(2).join(" ") || parts[1])
            else if (parts[0] === "interval") AmbientWallpaper.interval = parts[1]
            else if (parts[0] === "targets") AmbientWallpaper.targets = parseInt(parts[1])
            else if (parts[0] === "use") AmbientWallpaper.useNow(parseInt(parts[1]))
            return JSON.stringify({ enabled: AmbientWallpaper.enabled, source: AmbientWallpaper.source, key: AmbientWallpaper.sourceKey,
                                    interval: AmbientWallpaper.interval, targets: AmbientWallpaper.targets, busy: AmbientWallpaper.busy,
                                    status: AmbientWallpaper.statusText, file: AmbientWallpaper.currentFile,
                                    fileId: AmbientWallpaper.currentFileId, note: AmbientWallpaper.systemNote })
        }
        case "phone": commands.addFromPhone.trigger(); return "opened"
        case "phone-state": {
            const c = ambient.phoneDialog.controller
            return JSON.stringify({ state: c.state, error: c.error, url: c.url, token: c.token, folder: c.folder, shareId: c.shareId(),
                                    arrivals: c.arrivals, last: c.lastArrival, album: c.albumId })
        }
        case "phone-close": ambient.phoneDialog.close(); return "closed"
        case "look": {
            const parts = argument.split(" ")
            if (parts[0] === "viewer") AmbientLook.viewerBackground = parts[1]
            else if (parts[0] === "headers") AmbientLook.tintHeaders = parts[1] === "on"
            else if (parts[0] === "covers") AmbientLook.livingCovers = parts[1] === "on"
            return JSON.stringify({ viewer: AmbientLook.viewerBackground, headers: AmbientLook.tintHeaders, covers: AmbientLook.livingCovers,
                                    reduceMotion: AmbientLook.reduceMotion, increaseContrast: AmbientLook.increaseContrast,
                                    revision: AmbientLook.coverRevision })
        }
        case "guest": {
            const parts = argument.split("|")
            GuestMode.start(parts, parts.map(p => App.session.album(p).title || p), App.session.accountId)
            return String(GuestMode.active)
        }
        case "guest-dialog":
            if (argument === "close") { ambient.guestStartDialog.close(); return "closed" }
            commands.guestMode.trigger()
            return "opened"
        case "guest-end": GuestMode.requestEnd(); return String(GuestMode.active)
        case "guest-pin": GuestMode.endWithPin(argument); return "checking"
        case "guest-state": return ambient.guestWindow ? ambient.guestWindow.automationState() : JSON.stringify({ active: GuestMode.active })
        case "guest-viewer": if (ambient.guestWindow) ambient.guestWindow.openViewer(parseInt(argument) || 0); return "opened"
        case "guest-screenshot":
            if (!ambient.guestWindow)
                return "no guest window"
            ambient.guestWindow.contentItem.grabToImage(result => result.saveToFile(argument))
            return "grabbing"
        case "state":
            return JSON.stringify({ session: !!App.session, login: App.loginState, loginError: App.loginError, sync: App.session ? App.session.syncText : "",
                                    count: activeGrid && activeGrid.model ? activeGrid.model.count : -1,
                                    summary: App.session ? App.session.summary : {} })
        // Discover: open a tag, person or folder; what the map shows.
        case "open-tag":
        case "open-person":
        case "open-folder": {
            const target = name === "open-tag" ? "tags" : name === "open-person" ? "people" : "folders"
            navigate(target)
            const page = mainView ? mainView.stack.currentItem : null
            if (!page)
                return "no page"
            if (name === "open-tag")
                page.openTag(parseInt(argument.split(" ")[0]), argument.split(" ").slice(1).join(" "))
            else if (name === "open-person")
                page.openPerson(argument, true)
            else
                page.open(argument)
            return "opened"
        }
        case "tags-dialog":
            if (!activeGrid || activeGrid.selectionCount === 0)
                return "no selection"
            openTags(activeGrid.selectedFileIds())
            return "opened"
        case "close-dialog": tagsDialog.close(); return "closed"
        // linux-polish: closes the window's own dialogs between screenshots.
        case "close-popups":
            [tagsDialog, newAlbumDialog, deleteDialog, aboutDialog].forEach(d => d.close())
            discover.commandPalette.close()
            return "closed"
        // linux-polish: the Linux integrations (file-manager hooks, header bar) without a mouse.
        case "shell-install":
            return String(argument === "dolphin" ? ShellIntegration.installDolphinServiceMenu() : ShellIntegration.installNautilusScript())
        case "shell-remove":
            return String(argument === "dolphin" ? ShellIntegration.removeDolphinServiceMenu() : ShellIntegration.removeNautilusScript())
        case "csd-state":
            return JSON.stringify({ enabled: Csd.enabled, rounded: Csd.roundedCorners, start: Csd.startButtons, end: Csd.endButtons,
                                    source: Csd.layoutSource, flags: window.flags, visibility: window.visibility })
        case "tags-toggle": {
            const id = parseInt(argument)
            tagsDialog.setState(id, tagsDialog.stateOf(id) === Qt.Checked ? Qt.Unchecked : Qt.Checked)
            return String(tagsDialog.stateOf(id))
        }
        case "tags-create": tagsDialog.create(argument); return "creating"
        case "tags-ok": tagsDialog.accept(); return "applied"
        case "map-open": {
            const page = mainView ? mainView.stack.currentItem : null
            if (!page || !page.clusterModel)
                return "no map"
            const c = page.clusterModel.get(parseInt(argument) || 0)
            page.openCluster(c.regionKey, c.cover, c.count)
            return "opened " + c.count
        }
        // photographer: culling, compare, similar photos, Insights, "Edit in…" (CullServices.automation).
        case "cull": return cullServices.automation(argument)
        // Films: play, drive and export memory films.
        case "film": {
            const page = mainView ? mainView.stack.currentItem : null
            if (page && page.memoryModel)
                playFilm(page.memoryModel.get(parseInt(argument) || 0))
            else if (page && page.memoryId !== undefined && page.fileIds)
                playFilm({ memoryId: page.memoryId, title: page.memoryTitle, subtitle: page.memorySubtitle, fileIds: page.fileIds })
            else
                return "no memory"
            return "playing"
        }
        case "film-years": playThroughTheYears(argument); return "playing"
        // testdata: the memories of the Memories page in front, "index: title · subtitle (n items)".
        case "memories-list": {
            const page = mainView ? mainView.stack.currentItem : null
            if (!page || !page.memoryModel)
                return "no memories page"
            const rows = []
            for (let i = 0; i < page.memoryModel.count; ++i) {
                const m = page.memoryModel.get(i)
                rows.push(i + ": " + m.title + " · " + m.subtitle + " (" + m.fileIds.length + ")")
            }
            return rows.join("\n")
        }
        // testdata: silent variants (never play sound on a Mac in use): no music and muted before anything loads.
        case "film-quiet":
        case "film-years-quiet": {
            const result = automation(name === "film-quiet" ? "film" : "film-years", argument)
            if (filmLoader.item) {
                filmLoader.item.film.soundtrack = "none"
                filmLoader.item.film.muted = true
            }
            return result
        }
        case "film-state": return filmLoader.item ? filmLoader.item.automationState() : "no film"
        case "film-segments": {
            if (!filmLoader.item)
                return "no film"
            const f = filmLoader.item.film
            const list = []
            for (let i = 0; i < f.segmentCount; ++i) {
                const s = f.segment(i)
                list.push(s.kind + (s.shotKind && s.shotKind !== "photo" ? ":" + s.shotKind : "") + "@" + s.start.toFixed(1)) // testdata: video/live
            }
            return list.join(" ")
        }
        case "film-seek": if (filmLoader.item) filmLoader.item.film.seek(parseFloat(argument) || 0); return "sought"
        case "film-pause": if (filmLoader.item) filmLoader.item.film.pause(); return "paused"
        case "film-play": if (filmLoader.item) filmLoader.item.film.play(); return "playing"
        case "film-next": if (filmLoader.item) filmLoader.item.film.next(); return "next"
        case "film-style": if (filmLoader.item) filmLoader.item.film.style = argument; return "styled"
        case "film-music": if (filmLoader.item) filmLoader.item.film.soundtrack = argument; return "music"
        case "film-choose-music": if (filmLoader.item) { filmLoader.item.film.muted = true; filmLoader.item.film.chooseMusic(App.fileUrl(argument)) } return "choosing" // media-finish (stays muted)
        case "film-music-menu": if (filmLoader.item) filmLoader.item.openMusicMenu(); return "opened" // media-finish
        case "film-motion": if (filmLoader.item) filmLoader.item.film.reduceMotion = argument === "reduce"; return "motion"
        case "film-chrome": if (filmLoader.item) filmLoader.item.chromeVisible = argument !== "off"; return "chrome"
        case "film-export": {
            // "<path>|<720|1080>|<h264|hevc>": exports the film playing to a file.
            if (!filmLoader.item)
                return "no film"
            const parts = argument.split("|")
            if (parts[1])
                filmLoader.item.exporter.resolution = parseInt(parts[1])
            if (parts[2])
                filmLoader.item.exporter.codec = parts[2]
            filmLoader.item.exporter.start(parts[0] || "")
            return "exporting"
        }
        case "bandwidth": { // media-finish: "up|down none|automatic|limit [KB/s]", "metered 1|0|-1", or nothing: the summary
            const parts = argument.split(" ")
            if (parts[0] === "metered")
                TransferLimits.simulateMetered(parseInt(parts[1]))
            else if (parts[0] === "up" || parts[0] === "down") {
                if (parts[2]) parts[0] === "up" ? TransferLimits.uploadLimit = parseInt(parts[2]) : TransferLimits.downloadLimit = parseInt(parts[2])
                parts[0] === "up" ? TransferLimits.uploadMode = parts[1] : TransferLimits.downloadMode = parts[1]
            }
            return TransferLimits.summary
        }
        case "film-close": filmLoader.active = false; return "closed"
        case "year-review": navigate("yearReview", { year: parseInt(argument) }); return "opened"
        // delight-b: open its pages; the page in front answers "page <command>".
        case "delight": {
            const parts = argument.split(" ")
            const ids = (parts[1] || "").split(",").filter(x => x.length > 0).map(x => parseInt(x))
            if (parts[0] === "collage")
                return openDelightPage("CollagePage.qml", { fileIds: ids }) ? "opened" : "failed"
            if (parts[0] === "postcard")
                return openDelightPage("PostcardPage.qml", { fileId: ids[0] }) ? "opened" : "failed"
            if (parts[0] === "sticker")
                return openDelightPage("StickerBookPage.qml", { cutFileId: ids[0] }) ? "opened" : "failed"
            navigate(parts[0], {})
            return "navigated"
        }
        case "map-tiles": MapSettings.tileUrl = argument.length > 0 ? argument : MapSettings.defaultTileUrl; return MapSettings.tileUrl
        case "places-mode": MapSettings.placesMode = argument; navigate("places"); return MapSettings.placesMode
        case "settings-page": openSettings(); if (settingsWindow.item) settingsWindow.item.page = argument; return "shown"
        case "map-state": {
            const page = mainView ? mainView.stack.currentItem : null
            if (!page || !page.clusterModel)
                return "no map"
            const m = page.clusterModel
            return JSON.stringify({ points: m.pointCount, markers: m.count, clusterMs: m.lastClusterMs, bounds: m.bounds,
                                    tileError: MapSettings.tileError, features: App.session ? App.session.features : {} })
        }
        // server-verify: login (Login Flow v2, certificates), accounts and notifications without a mouse.
        case "sv-login": App.startLogin(argument); return "started"
        case "sv-login-cancel": App.cancelLogin(); return "cancelled"
        case "sv-login-state":
            return JSON.stringify({ state: App.loginState, error: App.loginError, url: App.loginUrl, certificate: App.pendingCertificate,
                                    accounts: App.accounts, session: App.session ? App.session.accountId : "",
                                    signedOut: App.session ? App.session.signedOut : false })
        case "sv-trust": App.trustPendingCertificate(); return "trusting"
        case "sv-switch-account": App.switchAccount(argument); return "switched"
        case "sv-remove-account": App.removeAccount(argument); return "removed"
        case "sv-notifications": return JSON.stringify({ mode: discover.notifications.mode, features: App.session ? App.session.features : {} })
        case "sv-desktop-client": return JSON.stringify({ accounts: App.desktopClientAccounts,
                                                          folders: App.session ? App.session.desktopClientFolders : [] })
        }
        // memory-perf: drags a sidebar row by some rows ("sidebar-drag memories -2"), as the mouse would.
        if (name === "sidebar-drag") {
            const parts = argument.split(" ")
            const column = mainView && mainView.sidebar ? mainView.sidebar.rowsColumn : null
            if (!column) return "no sidebar"
            for (let i = 0; i < column.children.length; ++i) {
                const child = column.children[i]
                if (child.rowId === parts[0] && child.dragger)
                    return JSON.stringify({ moved: child.dragger.simulate(parseInt(parts[1])), layout: JSON.parse(mainView.sidebar.layout.toJson()) })
            }
            return "no such row"
        }
        // memory-perf: what pictures take: the active grid's textures, the decoded previews, the footprint.
        if (name === "memory-release") { window.releaseResources(); return "released" }
        // memory-perf: smart offline ("smart-offline-state", "smart-offline-budget off|small|…", "smart-offline-update").
        if (name.startsWith("smart-offline-")) {
            const smart = Qt.createQmlObject("import Nextcloud.Photos; SmartOfflineModel {}", window)
            smart.session = App.session
            if (name === "smart-offline-budget") smart.budget = argument
            else if (name === "smart-offline-originals") smart.keepOriginals = argument === "on"
            else if (name === "smart-offline-update") smart.updateNow()
            else if (name === "smart-offline-remove") smart.removeAll()
            const result = JSON.stringify({ state: JSON.parse(smart.stateJson()), usage: smart.usageText, coverage: smart.coverageText,
                                            status: smart.statusText })
            smart.destroy()
            return result
        }
        if (name === "sync-refresh") { if (App.session) App.session.refresh(); return "refreshing" } // a refresh, not "Sync now"
        if (name === "memory-stats") {
            const cache = Qt.createQmlObject("import Nextcloud.Photos; CacheSettingsModel {}", window)
            cache.session = App.session
            const stats = { grid: activeGrid ? activeGrid.memoryStats() : ({}), decodedBytes: cache.memoryBytes,
                            residentMB: Math.round(PerfProbe.residentBytes() / 1048576) }
            cache.destroy()
            return JSON.stringify(stats)
        }
        // d8-quality: accessibility audit, the editable sidebar, motion and performance probes.
        if (name.startsWith("d8-") || name === "a11y-audit") {
            const handled = d8Automation(name, argument)
            if (handled !== "unknown")
                return handled
        }
        // win-verify: the updater (CI installs an older MSI and lets the app upgrade itself from a local feed):
        // `updates` (state), `updates check`, `updates install`.
        if (name === "updates") {
            if (argument === "check") Updates.checkNow()
            else if (argument === "install") Updates.downloadAndInstall()
            return JSON.stringify({ kind: Updates.packageKind, supported: Updates.supported, state: Updates.state,
                                    current: Updates.currentVersion, available: Updates.availableVersion,
                                    canInstall: Updates.canInstall, status: Updates.statusText })
        }
        // organize: Import Library…, smart album builder, Rename…, place from photo, GPX, folder rules.
        if (organize) {
            const handled = organize.automation(name, argument, activeGrid ? activeGrid.selectedFileIds() : [])
            if (handled !== "unknown")
                return handled
        }
        return "unknown command"
    }

    // d8-quality: the performance probe's scroll (constant speed, as a steady wheel or touchpad scroll) and its result.
    property var d8Frames: ({})
    NumberAnimation {
        id: d8ScrollAnimation
        property: "contentY"
        easing.type: Easing.Linear
        onFinished: window.d8Frames = JSON.parse(PerfProbe.stopRecording())
    }
    Component.onCompleted: PerfProbe.attach(window)

    // d8-quality: automation of the quality milestone (D8).
    function d8Automation(name, argument) {
        const sidebar = mainView ? mainView.sidebar : null
        switch (name) {
        case "a11y-audit": return AccessibilityAudit.run(window, argument, true)
        case "d8-a11y-on": AccessibilityAudit.activate(); return "active"
        case "d8-focus-next": { // Tab without a keyboard: moves the focus along the chain and says where it is
            const steps = parseInt(argument) || 1
            let item = window.activeFocusItem || window.contentItem
            for (let i = 0; i < steps; ++i)
                item = item.nextItemInFocusChain(true)
            if (item) item.forceActiveFocus(Qt.TabFocusReason)
            return item ? String(item) + " " + (item.text || item.Accessible.name || "") : "none"
        }
        case "d8-focus": { const f = window.activeFocusItem; return f ? String(f) + " " + (f.text || f.Accessible.name || "") : "none" }
        case "d8-sidebar": {
            if (!sidebar) return "no sidebar"
            const parts = argument.split(" ")
            const l = sidebar.layout
            if (parts[0] === "pin") l.pin(parts[1])
            else if (parts[0] === "unpin") l.unpin(parts[1])
            else if (parts[0] === "hide") l.setHidden(parts[1], true)
            else if (parts[0] === "show") l.setHidden(parts[1], false)
            else if (parts[0] === "up") l.move(parts[1], -1)
            else if (parts[0] === "down") l.move(parts[1], 1)
            else if (parts[0] === "pin-album") l.pinAlbum(parts[1])
            else if (parts[0] === "unpin-album") l.unpinAlbum(parts[1])
            else if (parts[0] === "restore") l.restoreDefaults()
            else if (parts[0] === "edit") sidebar.editSidebar()
            else if (parts[0] === "utilities") sidebar.utilitiesOpen = parts[1] !== "off"
            return l.toJson()
        }
        // Performance (SPEC §12): the cold start, frame times while scrolling, memory.
        case "d8-perf":
            return JSON.stringify({ firstGridMs: Math.round(PerfProbe.firstGridMs), uptimeMs: Math.round(PerfProbe.uptimeMs()),
                                    residentMB: Math.round(PerfProbe.residentBytes() / 1048576), frames: d8Frames,
                                    count: activeGrid && activeGrid.model ? activeGrid.model.count : -1,
                                    zoom: activeGrid ? activeGrid.zoomLevel : -1, columns: activeGrid ? activeGrid.columns : -1 })
        case "d8-scroll": { // "<pixels per second> <seconds>": scrolls the grid down (and up again at the end), recording frames
            if (!activeGrid)
                return "no grid"
            const parts = argument.split(" ")
            const speed = parseFloat(parts[0]) || 2000
            const seconds = parseFloat(parts[1]) || 5
            const flick = activeGrid.parent.parent
            const room = Math.max(0, flick.contentHeight - flick.height)
            const from = Math.min(flick.contentY, room)
            const distance = Math.min(speed * seconds, room - from)
            d8ScrollAnimation.target = flick
            d8ScrollAnimation.from = from
            d8ScrollAnimation.to = from + distance
            d8ScrollAnimation.duration = distance / speed * 1000
            d8Frames = ({})
            PerfProbe.startRecording()
            d8ScrollAnimation.start()
            return JSON.stringify({ from: from, to: from + distance, ms: d8ScrollAnimation.duration })
        }
        case "d8-cache-limit": { // bytes (0: automatic); the perf profile keeps its linked previews with a large limit
            const model = Qt.createQmlObject("import Nextcloud.Photos; CacheSettingsModel {}", window)
            model.session = App.session
            model.setLimit(parseFloat(argument) || 0)
            const limit = model.limitBytes
            model.destroy()
            return String(limit)
        }
        case "d8-motion": return JSON.stringify({ reduced: Motion.reduced, fast: Motion.fast, normal: Motion.normal, slow: Motion.slow,
                                                  zoomRunning: viewerZoom.running })
        }
        return "unknown"
    }

    /// Files or links handed over by a second launch or the command line.
    function openArguments(args) {
        if (GuestMode.active) // delight-a: links from outside open nothing in Guest Mode
            return
        const local = []
        for (let i = 0; i < args.length; ++i) {
            const text = args[i]
            if (text.startsWith("nc://login") || text.startsWith("nc://onetime-login"))
                App.loginWithLink(text)
            else if (text.startsWith("/") || text.startsWith("file:") || /^[A-Za-z]:[\\/]/.test(text))
                local.push(text) // a local file: the local viewer (SPEC §8.5; feat/qt-upload)
            else
                linkHandler.open(text) // share-offline: deep links, web and public album links (SPEC §4.8)
        }
        uploadController.openLocal(local)
    }

    // Manual upload, drag and drop, the local viewer (feat/qt-upload).
    readonly property alias uploadController: uploadController
    UploadController {
        id: uploadController
        anchors.fill: parent
        z: 11
    }

    Loader {
        id: contentLoader
        anchors.fill: parent
        sourceComponent: App.session ? mainViewComponent : loginComponent
    }

    Component {
        id: mainViewComponent
        MainView {}
    }

    Component {
        id: loginComponent
        LoginPage {}
    }

    // Films: a memory played as a film, filling the window (SPEC §7.1, Apple §15.1).
    readonly property bool filmActive: filmLoader.active
    function playFilm(memory) {
        filmLoader.active = true
        filmLoader.item.playMemory(memory)
    }
    function playThroughTheYears(person) {
        filmLoader.active = true
        filmLoader.item.playThroughTheYears(person)
    }
    Loader {
        id: filmLoader
        anchors.fill: parent
        active: false
        z: 12
        focus: active
        sourceComponent: FilmPlayer {
            onCloseRequested: filmLoader.active = false
        }
    }

    Loader {
        id: viewer
        property var model
        property int startIndex: 0
        anchors.fill: parent
        active: false
        z: 10
        focus: active
        // d8-quality: hidden while the photo zooms in, then shown (the zoom overlay hands over).
        opacity: viewerZoom.running && viewerZoom.opening ? 0 : 1
        sourceComponent: Viewer {
            model: viewer.model
            startIndex: viewer.startIndex
            infoVisible: window.infoVisible
            onCloseRequested: {
                const fileId = currentFileId
                viewer.active = false
                if (window.activeGrid && viewer.model) {
                    const index = viewer.model.indexOf(fileId)
                    if (index >= 0) {
                        window.activeGrid.selectIndex(index)
                        window.activeGrid.ensureVisible(index)
                        Qt.callLater(viewerZoom.zoom, false, viewer.model, index) // d8-quality: back into its tile
                    }
                    window.activeGrid.forceActiveFocus()
                }
            }
            onInfoToggled: window.infoVisible = !window.infoVisible
        }
    }

    // edit2: Apply Preset… on the selection.
    EditBatchDialog { id: editBatchDialog }

    // Editing (D5): the photo editor, over the viewer.
    Loader {
        id: editorLoader
        property var fileId: 0
        property string title: ""
        anchors.fill: parent
        active: false
        z: 15
        focus: active
        sourceComponent: Editor {
            fileId: editorLoader.fileId
            title: editorLoader.title
            onClosed: (saved, action) => {
                const id = editorLoader.fileId
                editorLoader.active = false
                if (action === "copy")
                    App.session.edits.saveAsCopy(id)
                else if (action === "apply")
                    App.session.edits.applyToFile(id)
                if (viewer.active && viewer.item)
                    viewer.item.forceActiveFocus()
                else if (window.activeGrid)
                    window.activeGrid.forceActiveFocus()
            }
        }
    }

    Loader {
        id: settingsWindow
        active: false
        sourceComponent: SettingsWindow {
            transientParent: window
            onClosing: settingsWindow.active = false
        }
        onLoaded: {
            item.show()
            item.requestActivate()
        }
    }

    // Import from a device (D3, SPEC §8.2): a window of its own, like Settings.
    Loader {
        id: importWindow
        active: false
        sourceComponent: ImportWindow {
            onClosing: importWindow.active = false
        }
        onLoaded: {
            item.show()
            item.requestActivate()
        }
    }

    Connections {
        target: Backup
        function onMessage(text) { banner.show(text) }
        function onShowImportRequested() {
            if (importWindow.active && importWindow.item) {
                importWindow.item.show()
                importWindow.item.raise()
            } else {
                importWindow.active = true
            }
        }
        function onDeviceAppeared(deviceId, label) {
            banner.show(qsTr("%1 is connected").arg(label), qsTr("Import…"), () => Backup.openImport(deviceId))
        }
    }

    // Discover: command palette, lock screen, notifications, desktop search (SPEC §5.5, §8.6, §10, §16.2).
    DiscoverServices {
        id: discover
        anchors.fill: parent
    }

    // photographer: culling view, Compare, "Show Similar", "Edit in…", the culling confirmation (SPEC §7.1 rows
    // §15.2, §15.5, §16.5).
    CullServices {
        id: cullServices
        anchors.fill: parent
        z: 12
    }

    // delight-a: wallpaper, photo frame, add from phone, look, guest mode (SPEC §8.8, §8.9, §16.8).
    AmbientServices {
        id: ambient
    }
    function hideForGuest() {
        settingsWindow.active = false
        importWindow.active = false
        closeViewer()
        window.hide()
    }
    function showAfterGuest() {
        window.show()
        window.raise()
        window.requestActivate()
    }
    function showGuestWindow() {
        if (ambient.guestWindow) {
            ambient.guestWindow.showFullScreen()
            ambient.guestWindow.raise()
            ambient.guestWindow.requestActivate()
        }
    }
    onClosing: close => { if (GuestMode.active) close.accepted = false }

    MessageBanner {
        id: banner
        z: 20
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 24
    }

    Connections {
        target: App
        function onMessage(text) { banner.show(text) }
    }

    // packaging: "Update available" for MSI and AppImage builds (SPEC §8.10).
    UpdatesBanner {
        z: 20
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: 20
        onDetailsRequested: window.openSettingsPage("about")
    }

    Connections {
        target: App.session
        ignoreUnknownSignals: true
        function onMessage(text) { banner.show(text) }
        function onExportFinished(count, folder, error) {
            if (error.length > 0)
                banner.show(qsTr("Export stopped: %1").arg(error))
            else
                banner.show(qsTr("Exported %n item(s).", "", count), qsTr("Show"), () => App.openFolder(folder))
        }
    }

    NewAlbumDialog {
        id: newAlbumDialog
        anchors.centerIn: parent
        onAccepted: {
            const id = App.session.createAlbum(albumName)
            if (pendingFileIds.length > 0)
                App.session.addToAlbum(id, pendingFileIds)
            window.navigate("album", { albumId: id, title: albumName })
        }
    }

    Dialog {
        id: deleteDialog
        property var fileIds: []
        anchors.centerIn: parent
        modal: true
        title: fileIds.length > 1 ? qsTr("Delete %n items?", "", fileIds.length) : qsTr("Delete this item?")
        standardButtons: Dialog.Cancel | Dialog.Yes
        contentWidth: 380 // linux-polish: a fixed width ends the dialog's implicitWidth binding loop
        Label {
            width: 380
            wrapMode: Text.Wrap
            text: App.session && App.session.features.trashbin
                  ? qsTr("Deleted items go to the trash bin of your Nextcloud, where they can be restored.")
                  : qsTr("Deleted items are removed from your Nextcloud.")
        }
        Component.onCompleted: {
            const yes = standardButton(Dialog.Yes)
            if (yes)
                yes.text = qsTr("Delete")
        }
        onAccepted: {
            App.session.deleteItems(fileIds)
            if (viewer.active && viewer.item)
                viewer.item.afterDelete()
            else if (window.activeGrid)
                window.activeGrid.clearSelection()
        }
    }

    FolderDialog {
        id: exportDialog
        title: qsTr("Export to Folder")
        onAccepted: {
            const ids = viewer.active ? [viewer.item.currentFileId] : window.activeGrid.selectedFileIds()
            App.session.exportItems(ids, selectedFolder.toString())
            banner.show(qsTr("Exporting %n item(s)…", "", ids.length))
        }
    }

    AboutDialog {
        id: aboutDialog
        anchors.centerIn: parent
    }

    // share-offline: links from outside (SPEC §4.8).
    LinkHandler {
        id: linkHandler
        anchors.fill: parent
    }
    // core-finish: Adjust Date & Time… / Adjust Location…
    MetadataDialogs { id: metadataDialogs }
    // organize: Import Library…, smart album builder, batch fixes, GPX, folder rules (SPEC §15.7, §16.4).
    readonly property alias organize: organizeServices
    OrganizeServices { id: organizeServices; anchors.fill: parent }
    function adjustDate(fileIds) { metadataDialogs.openDate(fileIds) }
    function adjustLocation(fileIds) { metadataDialogs.openLocation(fileIds) }
}
