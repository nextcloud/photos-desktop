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
    // Right-to-left languages: the whole window mirrors (SPEC §9.2); Icon mirrors the arrows that say a direction.
    LayoutMirroring.enabled: Qt.application.layoutDirection === Qt.RightToLeft
    LayoutMirroring.childrenInherit: true

    width: 1280
    height: 820
    minimumWidth: 720
    minimumHeight: 480
    visible: !startMinimized && !GuestMode.active // delight-a: Guest Mode shows its own window
    // Locked: nothing of the account in the title (task switchers and the taskbar show it).
    title: !AppLock.locked && viewer.active && viewer.item ? viewer.item.title + " – " + qsTr("Nextcloud Photos") : qsTr("Nextcloud Photos")
    color: windowChrome.radius > 0 ? "transparent" : Theme.contentBackground
    // linux-polish: GNOME draws its title bar in the app (client-side decorations, SPEC §6.3): the page headers are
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

    // MARK: Commands, shared by menus, toolbars and shortcuts (SPEC §6.7).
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
        // Manual upload (SPEC §7.16; feat/qt-upload): File › Upload Photos… (Ctrl+U), Upload Folder….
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
            // A narrow window: the sidebar opens over the page (MainView).
            onTriggered: window.mainView && window.mainView.sidebarCollapsed
                         ? window.mainView.toggleSidebarOverlay() : window.sidebarVisible = !window.sidebarVisible
        }
        readonly property Action syncNow: Action {
            text: qsTr("Sync Now")
            icon.name: Theme.iconName("sync")
            icon.source: Theme.iconSource("sync")
            // delight-a: F5 is the photo frame (SPEC-2026-11-27 §8.8); Sync Now takes Ctrl+Shift+R as on the Mac.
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
            onTriggered: Uploads.requestQuit() // asks first while uploads run (quitDialog)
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
        readonly property Action goRecent: Action {
            text: qsTr("Recently Added"); enabled: !!App.session
            onTriggered: window.navigate("recent")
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

        // Discover: memories, command palette, app lock (SPEC §6.2, §7.12, §8).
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
        // delight-a: photo frame, Add from Phone, Guest Mode (SPEC-2026-11-27 §8.8, §8.9, Apple §16.8).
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
        // organize: Import Library…, smart album builder, batch fixes, GPX geotagging (Apple §15.7, §16.4).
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
        // MARK: delight-b — collages, postcards, stickers, then and now, travel (Apple §15.6, §15.8.2, §15.8.3, §16.7)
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
    // delight-b: the weekly prompt's reminder while the app runs (Apple §16.7.3).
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

    /// Automation for screenshots and UI smoke tests (see main.cpp; debug builds or NCP_AUTOMATION=1): the commands are
    /// in Automation.qml.
    function automation(name, argument) {
        return automationHandler.run(name, argument)
    }
    Automation {
        id: automationHandler
        app: window
        // The window's parts its commands reach besides the window's own properties and functions (ids are not
        // visible outside this file).
        ui: QtObject {
            readonly property alias viewer: viewer
            readonly property alias viewerZoom: viewerZoom
            readonly property alias editorLoader: editorLoader
            readonly property alias filmLoader: filmLoader
            readonly property alias settingsWindow: settingsWindow
            readonly property alias linkHandler: linkHandler
            readonly property alias discover: discover
            readonly property alias ambient: ambient
            readonly property alias metadataDialogs: metadataDialogs
            readonly property alias tagsDialog: tagsDialog
            readonly property alias newAlbumDialog: newAlbumDialog
            readonly property alias deleteDialog: deleteDialog
            readonly property alias aboutDialog: aboutDialog
        }
    }

    Component.onCompleted: PerfProbe.attach(window)

    /// Files or links handed over by a second launch or the command line.
    function openArguments(args) {
        if (GuestMode.active) // delight-a: links from outside open nothing in Guest Mode
            return
        const local = []
        for (let i = 0; i < args.length; ++i) {
            const text = args[i]
            if (text.startsWith("nc://login") || text.startsWith("nc://onetime-login")) {
                // Never while the app lock is on: a login link from outside must not change accounts behind the lock.
                if (!AppLock.locked)
                    App.loginWithLink(text)
            } else if (text.startsWith("/") || text.startsWith("file:") || /^[A-Za-z]:[\\/]/.test(text))
                local.push(text) // a local file: the local viewer (SPEC-2026-11-27 §8.5; feat/qt-upload)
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

    // Films: a memory played as a film, filling the window (SPEC-2026-11-27 §7.1, Apple §15.1).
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

    // Import from a device (D3, SPEC §7.18): a window of its own, like Settings.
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

    // Discover: command palette, lock screen, notifications, desktop search (SPEC-2026-11-27 §5.5, §8.6, SPEC §8, Apple §16.2).
    DiscoverServices {
        id: discover
        anchors.fill: parent
    }

    // photographer: culling view, Compare, "Show Similar", "Edit in…", the culling confirmation (SPEC-2026-11-27 §7.1 rows
    // §15.2, §15.5, §16.5).
    CullServices {
        id: cullServices
        anchors.fill: parent
        z: 12
    }

    // delight-a: wallpaper, photo frame, add from phone, look, guest mode (SPEC-2026-11-27 §8.8, §8.9, Apple §16.8).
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

    // packaging: "Update available" for MSI and AppImage builds (SPEC §2).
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

    // Quit while uploads run (Uploads.requestQuit(); also the tray's Quit): they go on at the next start.
    Dialog {
        id: quitDialog
        anchors.centerIn: parent
        modal: true
        title: qsTr("Quit Nextcloud Photos?")
        standardButtons: Dialog.Cancel | Dialog.Ok
        contentWidth: 380
        Label {
            width: 380
            wrapMode: Text.Wrap
            text: qsTr("Uploads are still running. They continue the next time you start Nextcloud Photos.")
        }
        Component.onCompleted: {
            const ok = standardButton(Dialog.Ok)
            if (ok)
                ok.text = Theme.isWindows ? qsTr("Exit") : qsTr("Quit")
        }
        onAccepted: Qt.quit()
        Connections {
            target: Uploads
            function onQuitConfirmationRequested() {
                window.show()
                window.raise()
                window.requestActivate()
                quitDialog.open()
            }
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
    // Login links ask before they sign in (SPEC §5.1).
    LoginLinkDialog {
        parent: Overlay.overlay
        anchors.centerIn: parent
    }
    // core-finish: Adjust Date & Time… / Adjust Location…
    MetadataDialogs { id: metadataDialogs }
    // organize: Import Library…, smart album builder, batch fixes, GPX, folder rules (Apple §15.7, §16.4).
    readonly property alias organize: organizeServices
    OrganizeServices { id: organizeServices; anchors.fill: parent }
    function adjustDate(fileIds) { metadataDialogs.openDate(fileIds) }
    function adjustLocation(fileIds) { metadataDialogs.openLocation(fileIds) }
}
