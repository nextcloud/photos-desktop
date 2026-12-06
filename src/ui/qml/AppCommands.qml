// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// The app's commands, shared by menus, toolbars, the command palette and shortcuts (SPEC §6.7). One instance, in the
/// main window (Main.qml): the shortcuts of its actions belong to that window. Everything else reaches the actions
/// through the `Commands` singleton (`Commands.all.newAlbum`). What a command acts on comes from AppWindow (the grid in
/// front, the selection, the viewer); what it opens goes through Navigator.
QtObject {
    id: commands

    readonly property Action newAlbum: Action {
        text: qsTr("New Album…")
        icon.name: Theme.iconName("add")
        icon.source: Theme.iconSource("add")
        shortcut: StandardKey.New
        enabled: !!App.session
        onTriggered: Navigator.newAlbum()
    }
    // Manual upload (SPEC §7.16; feat/qt-upload): File › Upload Photos… (Ctrl+U), Upload Folder….
    readonly property Action upload: Action {
        text: qsTr("Upload Photos…")
        icon.name: Theme.iconName("upload")
        icon.source: Theme.iconSource("upload")
        shortcut: "Ctrl+U"
        enabled: !!App.session && !App.session.signedOut
        onTriggered: AppWindow.uploadController.chooseFiles()
    }
    readonly property Action uploadFolder: Action {
        text: qsTr("Upload Folder…")
        shortcut: Theme.isMac ? "Shift+Ctrl+U" : "Ctrl+Shift+U"
        enabled: !!App.session && !App.session.signedOut
        onTriggered: AppWindow.uploadController.chooseFolder()
    }
    readonly property Action exportSelection: Action {
        text: qsTr("Export…")
        icon.name: Theme.iconName("download")
        icon.source: Theme.iconSource("download")
        shortcut: "Ctrl+Shift+E"
        enabled: AppWindow.selection.count > 0
        onTriggered: Navigator.exportSelection()
    }
    readonly property Action selectAll: Action {
        text: qsTr("Select All")
        shortcut: StandardKey.SelectAll
        enabled: !!AppWindow.activeGrid && !AppWindow.viewerActive
        onTriggered: AppWindow.activeGrid.selectAll()
    }
    readonly property Action deselectAll: Action {
        text: qsTr("Deselect All")
        shortcut: StandardKey.Deselect
        enabled: AppWindow.selection.count > 0
        onTriggered: AppWindow.activeGrid.clearSelection()
    }
    readonly property Action favorite: Action {
        text: AppWindow.selection.allFavorite ? qsTr("Remove from Favorites") : qsTr("Add to Favorites")
        icon.name: Theme.iconName(AppWindow.selection.allFavorite ? "favorite-filled" : "favorite")
        icon.source: Theme.iconSource(AppWindow.selection.allFavorite ? "favorite-filled" : "favorite")
        shortcut: Theme.isMac ? "Ctrl+." : "Ctrl+D"
        enabled: AppWindow.selection.count > 0 || AppWindow.viewerActive
        onTriggered: {
            if (AppWindow.viewerActive) {
                AppWindow.viewer.toggleFavorite()
            } else {
                App.session.setFavorite(AppWindow.activeGrid.selectedFileIds(), !AppWindow.selection.allFavorite)
            }
        }
    }
    readonly property Action remove: Action {
        text: AppWindow.selection.count > 1 ? qsTr("Delete %n Items…", "", AppWindow.selection.count) : qsTr("Delete…")
        icon.name: Theme.iconName("trash")
        icon.source: Theme.iconSource("trash")
        enabled: AppWindow.selection.count > 0 || AppWindow.viewerActive
        onTriggered: Navigator.confirmDelete(AppWindow.viewerActive ? [AppWindow.viewer.currentFileId] : AppWindow.activeGrid.selectedFileIds())
    }
    readonly property Action info: Action {
        text: qsTr("Show Info")
        icon.name: Theme.iconName("info")
        icon.source: Theme.iconSource("info")
        shortcut: Theme.isWindows ? "Alt+Return" : "Ctrl+I"
        checkable: true
        checked: AppWindow.infoVisible
        onTriggered: AppWindow.infoVisible = !AppWindow.infoVisible
    }
    readonly property Action zoomIn: Action {
        text: qsTr("Zoom In")
        icon.name: Theme.iconName("zoom-in")
        icon.source: Theme.iconSource("zoom-in")
        shortcut: StandardKey.ZoomIn
        enabled: !!AppWindow.activeGrid && !AppWindow.viewerActive
        onTriggered: AppWindow.activeGrid.zoomIn()
    }
    readonly property Action zoomOut: Action {
        text: qsTr("Zoom Out")
        icon.name: Theme.iconName("zoom-out")
        icon.source: Theme.iconSource("zoom-out")
        shortcut: StandardKey.ZoomOut
        enabled: !!AppWindow.activeGrid && !AppWindow.viewerActive
        onTriggered: AppWindow.activeGrid.zoomOut()
    }
    readonly property Action squareTiles: Action {
        text: qsTr("Square Tiles")
        checkable: true
        checked: AppWindow.squareTiles
        shortcut: Theme.isMac ? "Alt+Ctrl+S" : "Ctrl+Alt+S"
        onTriggered: AppWindow.squareTiles = !AppWindow.squareTiles
    }
    readonly property Action toggleSidebar: Action {
        text: AppWindow.sidebarVisible ? qsTr("Hide Sidebar") : qsTr("Show Sidebar")
        icon.name: Theme.iconName("sidebar")
        icon.source: Theme.iconSource("sidebar")
        shortcut: Theme.isMac ? "Meta+Ctrl+S" : "F9"
        // A narrow window: the sidebar opens over the page (MainView).
        onTriggered: AppWindow.mainView && AppWindow.mainView.sidebarCollapsed
                     ? AppWindow.mainView.toggleSidebarOverlay() : AppWindow.sidebarVisible = !AppWindow.sidebarVisible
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
        onTriggered: AppWindow.mainView && AppWindow.mainView.focusSearch()
    }
    readonly property Action settings: Action {
        text: Theme.isGnome ? qsTr("Preferences") : Theme.isKde ? qsTr("Configure Nextcloud Photos…") : qsTr("Settings")
        icon.name: Theme.iconName("settings")
        icon.source: Theme.iconSource("settings")
        shortcut: Theme.isKde ? "Ctrl+Shift+," : "Ctrl+,"
        onTriggered: Navigator.openSettings()
    }
    readonly property Action about: Action {
        text: qsTr("About Nextcloud Photos")
        onTriggered: Navigator.showAbout()
    }
    // linux-polish: KDE's Settings › Show Menubar (Ctrl+M); without it the commands are in the toolbar's menu button.
    readonly property Action toggleMenuBar: Action {
        text: qsTr("Show Menubar")
        checkable: true
        checked: AppWindow.showMenuBar
        shortcut: "Ctrl+M"
        enabled: Theme.isKde
        onTriggered: AppWindow.showMenuBar = !AppWindow.showMenuBar
    }
    readonly property Action fullScreen: Action {
        text: AppWindow.fullScreen ? qsTr("Exit Full Screen") : qsTr("Enter Full Screen")
        shortcut: StandardKey.FullScreen
        onTriggered: AppWindow.window.visibility = AppWindow.fullScreen ? Window.Windowed : Window.FullScreen
    }
    readonly property Action quit: Action {
        text: Theme.isWindows ? qsTr("Exit") : qsTr("Quit")
        shortcut: StandardKey.Quit
        onTriggered: Uploads.requestQuit() // asks first while uploads run (quitDialog)
    }
    readonly property Action goLibrary: Action {
        text: qsTr("Library"); shortcut: "Ctrl+1"; enabled: !!App.session
        onTriggered: Navigator.navigate("library")
    }
    readonly property Action goPhotos: Action {
        text: qsTr("Photos"); shortcut: "Ctrl+2"; enabled: !!App.session
        onTriggered: Navigator.navigate("library", { kind: "photos" })
    }
    readonly property Action goVideos: Action {
        text: qsTr("Videos"); shortcut: "Ctrl+3"; enabled: !!App.session
        onTriggered: Navigator.navigate("library", { kind: "videos" })
    }
    readonly property Action goRecent: Action {
        text: qsTr("Recently Added"); enabled: !!App.session
        onTriggered: Navigator.navigate("recent")
    }
    readonly property Action goFavorites: Action {
        text: qsTr("Favorites"); shortcut: "Ctrl+4"; enabled: !!App.session
        onTriggered: Navigator.navigate("favorites")
    }
    readonly property Action goPlaces: Action {
        text: qsTr("Places"); shortcut: "Ctrl+6"; enabled: !!App.session
        onTriggered: Navigator.navigate("places")
    }
    readonly property Action goAlbums: Action {
        text: qsTr("Albums"); shortcut: "Ctrl+7"; enabled: !!App.session
        onTriggered: Navigator.navigate("albums")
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
        onTriggered: Navigator.navigate("shared")
    }
    // share-offline: public album links (SPEC §4.8, §7.6).
    readonly property Action openPublicLink: Action {
        text: qsTr("Open Public Link…")
        icon.name: Theme.iconName("link")
        icon.source: Theme.iconSource("link")
        onTriggered: Navigator.openPublicLink("")
    }

    // MARK: Editing (D5)
    readonly property Action editPhoto: Action {
        text: qsTr("Edit")
        icon.name: Theme.iconName("edit")
        icon.source: Theme.iconSource("edit")
        enabled: !AppWindow.editorActive && AppWindow.selection.editTargets.length === 1
        onTriggered: Navigator.openEditor(AppWindow.selection.editTargets[0])
    }
    readonly property Action rotateRight: Action {
        text: qsTr("Rotate Right")
        icon.name: Theme.iconName("rotate")
        icon.source: Theme.iconSource("rotate")
        shortcut: "Ctrl+R"
        enabled: AppWindow.selection.editTargets.length > 0
        onTriggered: AppWindow.editorActive ? AppWindow.editor.model.rotate(true) : App.session.edits.rotate(AppWindow.selection.editTargets, true)
    }
    readonly property Action rotateLeft: Action {
        text: qsTr("Rotate Left")
        icon.name: Theme.iconName("rotate-left")
        icon.source: Theme.iconSource("rotate-left")
        shortcut: "Ctrl+Alt+R"
        enabled: AppWindow.selection.editTargets.length > 0
        onTriggered: AppWindow.editorActive ? AppWindow.editor.model.rotate(false) : App.session.edits.rotate(AppWindow.selection.editTargets, false)
    }
    readonly property Action copyEdits: Action {
        text: qsTr("Copy Edits")
        shortcut: "Ctrl+Shift+C"
        enabled: AppWindow.editorActive || (AppWindow.selection.editTargets.length === 1 && AppWindow.selection.editsRevision >= 0
                                         && App.session.edits.hasLook(AppWindow.selection.editTargets[0]))
        onTriggered: AppWindow.editorActive ? AppWindow.editor.model.copyEdits() : App.session.edits.copyEdits(AppWindow.selection.editTargets[0])
    }
    readonly property Action pasteEdits: Action {
        text: qsTr("Paste Edits")
        shortcut: "Ctrl+Shift+V"
        enabled: !!App.session && !!App.session.edits && App.session.edits.canPaste && AppWindow.selection.editTargets.length > 0
        onTriggered: AppWindow.editorActive ? AppWindow.editor.model.pasteEdits() : App.session.edits.pasteEdits(AppWindow.selection.editTargets)
    }
    // edit2: a preset's look on the selected photos, with progress.
    readonly property Action applyPreset: Action {
        text: qsTr("Apply Preset…")
        enabled: !AppWindow.editorActive && AppWindow.selection.editTargets.length > 0 && !!App.session && !!App.session.edits
        onTriggered: Navigator.applyPreset(AppWindow.selection.editTargets.slice())
    }
    readonly property Action revertEdits: Action {
        text: qsTr("Revert to Original")
        enabled: !AppWindow.editorActive && AppWindow.selection.editsRevision >= 0 && AppWindow.selection.editTargets.some(id => App.session.edits.hasEdit(id))
        onTriggered: AppWindow.selection.editTargets.forEach(id => App.session.edits.revert(id))
    }

    // Discover: memories, command palette, app lock (SPEC §6.2, §7.12, §8).
    readonly property Action goMemories: Action {
        text: qsTr("Memories"); shortcut: "Ctrl+5"; enabled: !!App.session
        onTriggered: Navigator.navigate("memories")
    }
    readonly property Action commandPalette: Action {
        text: Theme.isMac ? qsTr("Quick Actions…") : qsTr("Command Palette…")
        icon.name: Theme.iconName("search")
        icon.source: Theme.iconSource("search")
        shortcut: "Ctrl+K"
        enabled: !!App.session && !AppLock.locked
        onTriggered: Navigator.openCommandPalette("")
    }
    // delight-a: photo frame, Add from Phone, Guest Mode (SPEC-2026-11-27 §8.8, §8.9, Apple §16.8).
    readonly property Action photoFrame: Action {
        text: qsTr("Photo Frame")
        icon.name: Theme.iconName("slideshow")
        icon.source: Theme.iconSource("slideshow")
        shortcut: "F5"
        enabled: !!App.session && !AppLock.locked
        onTriggered: Navigator.openPhotoFrame()
    }
    readonly property Action addFromPhone: Action {
        text: qsTr("Add from Phone…")
        icon.name: Theme.iconName("phone")
        icon.source: Theme.iconSource("phone")
        enabled: !!App.session && !App.session.signedOut && !!App.session.features.publicLinks
        onTriggered: {
            const page = AppWindow.mainView ? AppWindow.mainView.stack.currentItem : null
            const own = page && page.albumId && page.albumId.length > 0 && page.album && !page.album.isShared
            Navigator.addFromPhone(own ? page.albumId : "", own ? (page.album.title || "") : "")
        }
    }
    readonly property Action guestMode: Action {
        text: qsTr("Guest Mode…")
        icon.name: Theme.iconName("guest")
        icon.source: Theme.iconSource("guest")
        enabled: !!App.session && !AppLock.locked && !GuestMode.active
        onTriggered: Navigator.startGuestMode()
    }
    // organize: Import Library…, smart album builder, batch fixes, GPX geotagging (Apple §15.7, §16.4).
    readonly property Action importLibrary: Action {
        text: qsTr("Import Library…")
        icon.name: Theme.iconName("import-library")
        icon.source: Theme.iconSource("import-library")
        enabled: !!App.session
        onTriggered: AppWindow.organize.openImport()
    }
    readonly property Action newSmartAlbum: Action {
        text: qsTr("New Smart Album…")
        icon.name: Theme.iconName("smart-album")
        icon.source: Theme.iconSource("smart-album")
        enabled: !!App.session
        onTriggered: AppWindow.organize.newSmartAlbum()
    }
    readonly property Action renameSelection: Action {
        text: qsTr("Rename…")
        icon.name: Theme.iconName("rename")
        icon.source: Theme.iconSource("rename")
        enabled: !!App.session && AppWindow.selection.count > 0 && !AppWindow.viewerActive
        onTriggered: AppWindow.organize.rename(AppWindow.activeGrid.selectedFileIds())
    }
    readonly property Action locationFromPhoto: Action {
        text: qsTr("Set Location from Photo…")
        enabled: !!App.session && AppWindow.selection.count > 0 && !AppWindow.viewerActive
        onTriggered: AppWindow.organize.placeFromPhoto(AppWindow.activeGrid.selectedFileIds())
    }
    readonly property Action geotagFromTrack: Action {
        text: qsTr("Geotag from GPS Track…")
        icon.name: Theme.iconName("route")
        icon.source: Theme.iconSource("route")
        enabled: !!App.session
        onTriggered: AppWindow.organize.geotag(AppWindow.activeGrid && !AppWindow.viewerActive ? AppWindow.activeGrid.selectedFileIds() : [])
    }
    readonly property Action lockNow: Action {
        text: qsTr("Lock Now")
        icon.name: Theme.iconName("lock")
        icon.source: Theme.iconSource("lock")
        enabled: AppLock.enabled && !AppLock.locked
        onTriggered: AppLock.lockNow()
    }

    // photographer: culling, compare, similar photos, Insights (Apple §15.2, §15.5, §16.5; they act through
    // AppWindow.cull, CullServices.qml).
    readonly property Action cullingView: Action {
        text: qsTr("Culling View")
        icon.name: Theme.iconName("culling")
        icon.source: Theme.iconSource("culling")
        shortcut: Theme.isMac ? "Alt+Ctrl+L" : "Ctrl+Alt+L"
        enabled: !!AppWindow.cull && !!AppWindow.activeGrid && !!AppWindow.activeGrid.model && AppWindow.activeGrid.model.count > 0
                 && !AppWindow.cull.busy
        onTriggered: AppWindow.cull.openCullingView()
    }
    readonly property Action compare: Action {
        text: qsTr("Compare")
        icon.name: Theme.iconName("compare")
        icon.source: Theme.iconSource("compare")
        enabled: !!AppWindow.cull && AppWindow.selection.count >= 2 && AppWindow.selection.count <= 4 && !AppWindow.cull.busy
        onTriggered: AppWindow.cull.openCompare(AppWindow.activeGrid.selectedFileIds())
    }
    readonly property Action showSimilar: Action {
        text: qsTr("Show Similar")
        icon.name: Theme.iconName("similar")
        icon.source: Theme.iconSource("similar")
        enabled: !!AppWindow.cull && AppWindow.cull.photoTarget() !== 0
        onTriggered: AppWindow.cull.showSimilar(AppWindow.cull.photoTarget())
    }
    readonly property Action undoRating: Action {
        text: AppWindow.cull ? AppWindow.cull.actions.undoText : ""
        shortcut: StandardKey.Undo
        enabled: !!AppWindow.cull && AppWindow.cull.actions.canUndo && !AppWindow.editorActive
        onTriggered: AppWindow.cull.actions.undo()
    }
    readonly property Action autoAdvance: Action {
        text: qsTr("Auto-Advance")
        checkable: true
        checked: !!AppWindow.cull && AppWindow.cull.actions.autoAdvance
        onTriggered: AppWindow.cull.actions.autoAdvance = !AppWindow.cull.actions.autoAdvance
    }
    readonly property Action deleteRejected: Action {
        text: qsTr("Delete Rejected…")
        enabled: !!App.session
        onTriggered: AppWindow.cull.confirmDeleteRejected()
    }
    readonly property Action goInsights: Action {
        text: qsTr("Insights")
        icon.name: Theme.iconName("insights")
        icon.source: Theme.iconSource("insights")
        enabled: !!App.session
        onTriggered: Navigator.navigate("insights")
    }
    // MARK: delight-b — collages, postcards, stickers, then and now, travel (Apple §15.6, §15.8.2, §15.8.3, §16.7)
    readonly property Action createCollage: Action {
        text: qsTr("Create Collage…")
        icon.name: Theme.iconName("collage")
        icon.source: Theme.iconSource("collage")
        enabled: !!App.session && AppWindow.selection.photoTargets.length > 0
        onTriggered: Navigator.openDelightPage("CollagePage.qml", { fileIds: AppWindow.selection.photoTargets })
    }
    readonly property Action sendPostcard: Action {
        text: Theme.isMac ? qsTr("Send as Postcard…") : qsTr("Send as postcard…")
        icon.name: Theme.iconName("postcard")
        icon.source: Theme.iconSource("postcard")
        enabled: !!App.session && AppWindow.selection.photoTargets.length === 1
        onTriggered: Navigator.openDelightPage("PostcardPage.qml", { fileId: AppWindow.selection.photoTargets[0] })
    }
    readonly property Action makeSticker: Action {
        text: qsTr("Make Sticker…")
        icon.name: Theme.iconName("sticker")
        icon.source: Theme.iconSource("sticker")
        enabled: !!App.session && AppWindow.selection.photoTargets.length === 1
        onTriggered: Navigator.openDelightPage("StickerBookPage.qml", { cutFileId: AppWindow.selection.photoTargets[0] })
    }
}
