// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import Nextcloud.Photos
import Nextcloud.Photos.Core
import "ViewerStages.js" as ViewerStages

/// Automation for screenshots and UI smoke tests (see main.cpp; debug builds or NCP_AUTOMATION=1): the commands of
/// `nextcloud-photos --automation "<command> [argument]"`, as a table command → handler. The main window loads this
/// file only when automation is on (Main.qml); the table is added to AutomationRegistry, which runs the commands.
/// More commands are added by the parts that own what they drive: OverlaysAutomation.qml (viewer, editor, films,
/// Settings, links, the window's dialogs), CullServices (`cull …`), OrganizeServices, MetadataDialogs (`metadata …`),
/// UploadController (`capture …`, `local …`) and MainView (`page …`: the page in front answers).
QtObject {
    id: automation

    /// The main window.
    required property ApplicationWindow mainWindow

    Component.onCompleted: AutomationRegistry.register(commands)

    /// The page in front (MainView's stack), or null.
    function currentPage() {
        return AppWindow.mainView ? AppWindow.mainView.stack.currentItem : null
    }

    /// A handler gets the command's argument (the text after the name) and the name, and returns the answer.
    readonly property var commands: ({
        "navigate": argument => {
            // "<route> [text]": the text fills the route's first argument (MainView.routes).
            const parts = argument.split(" ")
            const route = AppWindow.mainView ? AppWindow.mainView.routes[parts[0]] : undefined
            const args = {}
            if (parts.length > 1 && route && route.args && route.args.length > 0)
                args[route.args[0]] = parts.slice(1).join(" ")
            return AppWindow.mainView && AppWindow.mainView.navigate(parts[0], args) ? "navigated" : "no such page"
        },
        "viewer": argument => {
            if (AppWindow.activeGrid && AppWindow.activeGrid.model) {
                Navigator.openViewer(AppWindow.activeGrid.model, parseInt(argument) || 0)
                return "opened"
            }
            return "no grid"
        },
        "close-viewer": argument => { Navigator.closeViewer(); return "closed" },
        // viewer-stage: the photo stage of a viewer (`stage [library|local|public|guest] state|zoom-in|fit|…`, `stage mute`).
        "stage": argument => ViewerStages.run(argument),
        "info": argument => { AppWindow.infoVisible = !AppWindow.infoVisible; return String(AppWindow.infoVisible) },
        "select": argument => { if (AppWindow.activeGrid) AppWindow.activeGrid.selectIndex(parseInt(argument) || 0); return String(AppWindow.selection.count) },
        "select-all": argument => { if (AppWindow.activeGrid) AppWindow.activeGrid.selectAll(); return String(AppWindow.selection.count) },
        "zoom-in": argument => { if (AppWindow.activeGrid) AppWindow.activeGrid.zoomIn(); return AppWindow.activeGrid ? String(AppWindow.activeGrid.zoomLevel) : "" },
        "zoom-out": argument => { if (AppWindow.activeGrid) AppWindow.activeGrid.zoomOut(); return AppWindow.activeGrid ? String(AppWindow.activeGrid.zoomLevel) : "" },
        "scroll": argument => { if (AppWindow.activeGrid) AppWindow.activeGrid.scrollToFraction(parseFloat(argument) || 0); return "scrolled" },
        "settings": argument => { if (argument) Navigator.openSettingsPage(argument); else Navigator.openSettings(); return "opened" },
        "resize": argument => { const wh = argument.split("x"); mainWindow.width = parseInt(wh[0]); mainWindow.height = parseInt(wh[1]); return "resized" },
        "geometry": argument => {
            if (!AppWindow.activeGrid)
                return "no grid"
            const p = AppWindow.activeGrid.mapToItem(null, 0, 0)
            return JSON.stringify({ x: p.x, y: p.y, w: AppWindow.activeGrid.width, h: AppWindow.activeGrid.height, columns: AppWindow.activeGrid.columns,
                                    window: [mainWindow.width, mainWindow.height] })
        },
        // Where the sidebar (or the Windows rail in its place) and the page are in the window: right-to-left puts the
        // sidebar on the right.
        "layout": argument => {
            const view = AppWindow.mainView
            if (!view)
                return "no main view"
            const slot = view.sidebarSlot.mapToItem(null, 0, 0)
            const page = view.stack.mapToItem(null, 0, 0)
            return JSON.stringify({ rightToLeft: Application.layoutDirection === Qt.RightToLeft, sidebarShown: view.sidebarSlot.visible,
                                    sidebar: [Math.round(slot.x), Math.round(view.sidebarSlot.width)],
                                    page: [Math.round(page.x), Math.round(view.stack.width)], window: mainWindow.width })
        },
        // Manual upload and the local viewer (feat/qt-upload).
        "upload": argument => String(AppWindow.uploadController.uploadUrls(argument.split("|"), AppWindow.uploadController.currentAlbumId())),
        "upload-album": argument => { const parts = argument.split("|"); return String(Uploads.uploadToAlbumNamed(parts.slice(1), parts[0])) },
        "transfers": argument => { AppWindow.uploadController.showTransfers(null); return JSON.stringify({ count: Uploads.count, running: Uploads.running, summary: Uploads.summary }) },
        "open-local": argument => { AppWindow.uploadController.openLocal([argument]); return "opened" },
        "upload-request": argument => JSON.stringify({ pending: UploadRouter.pendingCount, dialog: AppWindow.uploadController.uploadDialogRequest() }),
        "close-local": argument => { AppWindow.uploadController.closeLocal(); return "closed" },
        "cancel-uploads": argument => { Uploads.cancelAll(); return "cancelled" },
        "retry-uploads": argument => { Uploads.retryFailed(); for (let i = 0; i < Uploads.count; ++i) Uploads.retry(i); return "retried" },
        "local-info": argument => { AppWindow.uploadController.toggleLocalInfo(); return "toggled" },
        // Backup and device import (D3)
        "backup-settings": argument => { Navigator.openSettingsPage("backup"); return "opened" },
        "import": argument => {
            if (Backup.devices.length === 0)
                return "no device"
            Backup.openImport(Backup.devices[0].id)
            return "opening " + Backup.devices[0].label
        },
        "backup-state": argument => {
            return JSON.stringify({ enabled: Backup.enabled, phase: Backup.phase, state: Backup.stateText,
                                    summary: Backup.summaryText, detail: Backup.detailText, counts: Backup.counts,
                                    alreadyOnServer: Backup.alreadyOnServer, willUpload: Backup.willUpload,
                                    devices: Backup.devices, importNew: Backup.importNewCount, importTotal: Backup.importTotalCount,
                                    importProgress: Backup.importProgressText, importRunning: Backup.importRunning })
        },
        "backup-enable": argument => { Backup.setEnabled(argument !== "off"); return String(Backup.enabled) },
        "backup-add-source": argument => Backup.addSource(App.fileUrl(argument)) || "added",
        "backup-remove-source": argument => { Backup.removeSource(argument); return "removed" },
        "backup-option": argument => {
            const key = argument.split("=")[0]
            const value = argument.split("=").slice(1).join("=")
            Backup.setOption(key, value === "true" ? true : value === "false" ? false : value)
            return "set"
        },
        "backup-pause": argument => { Backup.pauseFor(parseInt(argument) || 60); return Backup.pauseReason },
        "backup-resume": argument => { Backup.resume(); return "resumed" },
        "close-window": argument => { Qt.callLater(mainWindow.close); return "closing" },
        "backup-confirm": argument => { Backup.confirmFirstRun(); return "confirmed" },
        "backup-now": argument => { Backup.backUpNow(); return "started" },
        "import-start": argument => {
            const parts = argument.split("|")
            Backup.startImport(parts[0] || "", parts[1] || "", parts[2] === "delete", "")
            return "importing"
        },
        "share": argument => {
            if (AppWindow.mainView && AppWindow.mainView.stack.currentItem && AppWindow.mainView.stack.currentItem.openShareDialog) {
                AppWindow.mainView.stack.currentItem.openShareDialog()
                return "opened"
            }
            return "no album"
        },
        "share-with": argument => {
            // "<albumId>|<user>|link": the user and a public link as collaborators (through the outbox).
            const parts = argument.split("|")
            const list = [{ id: parts[1], label: parts[1], type: 0 }]
            if (parts[2] === "link")
                list.push({ id: "", label: "Public link", type: 3 })
            App.session.setAlbumCollaborators(parts[0], list)
            return "queued"
        },
        "offline-album": argument => {
            const album = App.session.album(argument)
            App.session.offline.pinAlbum(argument, album.title || argument)
            return "pinned"
        },
        "offline-selection": argument => { App.session.offline.pinSelection(AppWindow.activeGrid.selectedFileIds()); return "pinned" },
        "offline-state": argument => {
            return JSON.stringify({ pinned: App.session.offline.pinned, files: App.session.offline.fileCount,
                                    bytes: App.session.offline.totalBytes, status: App.session.offline.statusText })
        },
        "local-copy": argument => App.session.localCopy(parseInt(argument)),
        "presets": argument => JSON.stringify(App.session.edits.presets.presets), // edit2
        "preset-delete": argument => { App.session.edits.presets.remove(argument); return "ok" }, // edit2
        "apply-preset": argument => { // edit2: "<preset id>" on the selection
            App.session.edits.presets.applyToPhotos(argument, AppWindow.selection.editTargets)
            return String(AppWindow.selection.editTargets.length)
        },
        "edit-revert": argument => { App.session.edits.revert(parseInt(argument)); return "ok" },
        "edit-refresh": argument => { App.session.edits.refresh(true); return "ok" },
        "edit-command": argument => { if (Commands.all[argument] && Commands.all[argument].enabled) { Commands.all[argument].trigger(); return "triggered" } return "disabled" },
        "edit-apply": argument => { App.session.edits.applyToFile(parseInt(argument)); return "ok" },
        "edit-copy-file": argument => { App.session.edits.saveAsCopy(parseInt(argument)); return "ok" },
        "edit-restore": argument => { App.session.edits.restoreOriginal(parseInt(argument)); return "ok" },
        // core-finish: sync, viewer video state, diagnostics export
        "sync": argument => { if (App.session) App.session.syncNow(); return "syncing" },
        "command": argument => { if (Commands.all[argument]) { Commands.all[argument].trigger(); return "triggered" } return "no such command" },
        "export-diagnostics": argument => Diagnostics.exportTo(argument) ? "exporting" : "failed",
        "diagnostics": argument => JSON.stringify({ available: Diagnostics.available, keepLog: Diagnostics.keepLog, policy: App.policy }),
        "adjust-date": argument => { Navigator.adjustDate(AppWindow.activeGrid ? AppWindow.activeGrid.selectedFileIds() : []); return "opened" },
        "adjust-location": argument => { Navigator.adjustLocation(AppWindow.activeGrid ? AppWindow.activeGrid.selectedFileIds() : []); return "opened" },
        "open-memory": argument => {
            const page = currentPage()
            if (!page || !page.memoryModel)
                return "no memories page"
            page.open(page.memoryModel.get(parseInt(argument) || 0))
            return "opened"
        },
        "search": argument => { Navigator.navigate("search", { text: argument }); return "searching" },
        "search-submit": argument => { Navigator.navigate("search", { text: argument, submit: true }); return "submitted" },
        "search-suggest": argument => {
            const page = currentPage()
            if (!page || !page.isSearchPage)
                return "no search page"
            page.search.addSuggestion(parseInt(argument) || 0)
            return JSON.stringify(page.search.chips.map(c => c.label))
        },
        "search-state": argument => {
            const page = currentPage()
            if (!page || !page.isSearchPage)
                return "no search page"
            return JSON.stringify({ chips: page.search.chips.map(c => c.label), suggestions: page.search.suggestions.map(c => c.label),
                                    understood: page.search.understood.map(c => c.label), query: page.search.queryKey })
        },
        "save-smart-album": argument => {
            const page = currentPage()
            if (!page || !page.isSearchPage)
                return "no search page"
            page.search.applyUnderstood()
            return page.search.saveSmartAlbum(argument)
        },
        "applock": argument => String(AppLock.setEnabled(argument !== "off")),
        "applock-timeout": argument => { AppLock.timeout = parseInt(argument) || 0; return String(AppLock.timeout) },
        "set-pin": argument => { AppLock.setPin(argument); return "saving" },
        "lock": argument => { AppLock.lockNow(); return String(AppLock.locked) },
        "unlock-pin": argument => { AppLock.unlockWithPin(argument); return "checking" },
        "archive-pin": argument => { AppLock.unlockArchiveWithPin(argument); return "checking" },
        "applock-state": argument => {
            return JSON.stringify({ enabled: AppLock.enabled, locked: AppLock.locked, hasPin: AppLock.hasPin,
                                    system: AppLock.systemAuthAvailable, lockout: AppLock.lockoutRemaining,
                                    archive: AppLock.archiveUnlocked, message: AppLock.message })
        },
        "wallpaper": argument => {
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
        },
        "phone": argument => { Commands.all.addFromPhone.trigger(); return "opened" },
        "look": argument => {
            const parts = argument.split(" ")
            if (parts[0] === "viewer") AmbientLook.viewerBackground = parts[1]
            else if (parts[0] === "headers") AmbientLook.tintHeaders = parts[1] === "on"
            else if (parts[0] === "covers") AmbientLook.livingCovers = parts[1] === "on"
            return JSON.stringify({ viewer: AmbientLook.viewerBackground, headers: AmbientLook.tintHeaders, covers: AmbientLook.livingCovers,
                                    reduceMotion: AmbientLook.reduceMotion, increaseContrast: AmbientLook.increaseContrast,
                                    desktop: Theme.desktop, rightToLeft: Application.layoutDirection === Qt.RightToLeft,
                                    // What the platform says; "unknown" (the offscreen platform) is light for Theme.
                                    colorScheme: Qt.styleHints.colorScheme === Qt.ColorScheme.Dark ? "dark"
                                                 : Qt.styleHints.colorScheme === Qt.ColorScheme.Light ? "light" : "unknown",
                                    revision: AmbientLook.coverRevision })
        },
        "guest": argument => {
            const parts = argument.split("|")
            GuestMode.start(parts, parts.map(p => App.session.album(p).title || p), App.session.accountId)
            return String(GuestMode.active)
        },
        "guest-end": argument => { GuestMode.requestEnd(); return String(GuestMode.active) },
        "guest-pin": argument => { GuestMode.endWithPin(argument); return "checking" },
        "state": argument => {
            return JSON.stringify({ session: !!App.session, login: App.loginState, loginError: App.loginError, sync: App.session ? App.session.syncText : "",
                                    count: AppWindow.activeGrid && AppWindow.activeGrid.model ? AppWindow.activeGrid.model.count : -1,
                                    summary: App.session ? App.session.summary : {} })
        },
        // Discover: open a tag, person or folder; what the map shows.
        "open-tag": argument => {
            // "<tag id> <name>"
            return AppWindow.mainView.navigate("tag", { tagId: parseInt(argument.split(" ")[0]), name: argument.split(" ").slice(1).join(" ") }) ? "opened" : "no page"
        },
        "open-person": argument => AppWindow.mainView.navigate("person", { name: argument }) ? "opened" : "no page",
        "open-folder": argument => AppWindow.mainView.navigate("folder", { path: argument }) ? "opened" : "no page",
        "tags-dialog": argument => {
            if (!AppWindow.activeGrid || AppWindow.activeGrid.selectionCount === 0)
                return "no selection"
            Navigator.openTags(AppWindow.activeGrid.selectedFileIds())
            return "opened"
        },
        // linux-polish: the Linux integrations (file-manager hooks, header bar) without a mouse.
        "shell-install": argument => String(argument === "dolphin" ? ShellIntegration.installDolphinServiceMenu() : ShellIntegration.installNautilusScript()),
        "shell-remove": argument => String(argument === "dolphin" ? ShellIntegration.removeDolphinServiceMenu() : ShellIntegration.removeNautilusScript()),
        "csd-state": argument => {
            return JSON.stringify({ enabled: Csd.enabled, rounded: Csd.roundedCorners, start: Csd.startButtons, end: Csd.endButtons,
                                    source: Csd.layoutSource, flags: mainWindow.flags, visibility: mainWindow.visibility })
        },
        "map-open": argument => {
            const page = currentPage()
            if (!page || !page.clusterModel)
                return "no map"
            const c = page.clusterModel.get(parseInt(argument) || 0)
            page.openCluster(c.regionKey, c.cover, c.count)
            return "opened " + c.count
        },
        // Films: play, drive and export memory films.
        "film": argument => {
            const page = currentPage()
            if (page && page.memoryModel)
                Navigator.playFilm(page.memoryModel.get(parseInt(argument) || 0))
            else if (page && page.memoryId !== undefined && page.fileIds)
                Navigator.playFilm({ memoryId: page.memoryId, title: page.memoryTitle, subtitle: page.memorySubtitle, fileIds: page.fileIds })
            else
                return "no memory"
            return "playing"
        },
        "film-years": argument => { Navigator.playThroughTheYears(argument); return "playing" },
        // testdata: the memories of the Memories page in front, "index: title · subtitle (n items)".
        "memories-list": argument => {
            const page = currentPage()
            if (!page || !page.memoryModel)
                return "no memories page"
            const rows = []
            for (let i = 0; i < page.memoryModel.count; ++i) {
                const m = page.memoryModel.get(i)
                rows.push(i + ": " + m.title + " · " + m.subtitle + " (" + m.fileIds.length + ")")
            }
            return rows.join("\n")
        },
        "bandwidth": argument => { // media-finish: "up|down none|automatic|limit [KB/s]", "metered 1|0|-1", or nothing: the summary
            const parts = argument.split(" ")
            if (parts[0] === "metered")
                TransferLimits.simulateMetered(parseInt(parts[1]))
            else if (parts[0] === "up" || parts[0] === "down") {
                if (parts[2]) parts[0] === "up" ? TransferLimits.uploadLimit = parseInt(parts[2]) : TransferLimits.downloadLimit = parseInt(parts[2])
                parts[0] === "up" ? TransferLimits.uploadMode = parts[1] : TransferLimits.downloadMode = parts[1]
            }
            return TransferLimits.summary
        },
        "year-review": argument => { Navigator.navigate("yearReview", { year: parseInt(argument) }); return "opened" },
        // delight-b: open its pages; the page in front answers "page <command>".
        "delight": argument => {
            const parts = argument.split(" ")
            const ids = (parts[1] || "").split(",").filter(x => x.length > 0).map(x => parseInt(x))
            if (parts[0] === "collage")
                return Navigator.openDelightPage("CollagePage.qml", { fileIds: ids }) ? "opened" : "failed"
            if (parts[0] === "postcard")
                return Navigator.openDelightPage("PostcardPage.qml", { fileId: ids[0] }) ? "opened" : "failed"
            if (parts[0] === "sticker")
                return Navigator.openDelightPage("StickerBookPage.qml", { cutFileId: ids[0] }) ? "opened" : "failed"
            return AppWindow.mainView.navigate(parts[0], {}) ? "navigated" : "no such page"
        },
        "map-tiles": argument => { MapSettings.tileUrl = argument.length > 0 ? argument : MapSettings.defaultTileUrl; return MapSettings.tileUrl },
        "places-mode": argument => { MapSettings.placesMode = argument; Navigator.navigate("places"); return MapSettings.placesMode },
        "map-state": argument => {
            const page = currentPage()
            if (!page || !page.clusterModel)
                return "no map"
            const m = page.clusterModel
            return JSON.stringify({ points: m.pointCount, markers: m.count, clusterMs: m.lastClusterMs, bounds: m.bounds,
                                    tileError: MapSettings.tileError, features: App.session ? App.session.features : {} })
        },
        // server-verify: login (Login Flow v2, certificates), accounts and notifications without a mouse.
        "sv-login": argument => { App.startLogin(argument); return "started" },
        "sv-login-cancel": argument => { App.cancelLogin(); return "cancelled" },
        "sv-login-state": argument => {
            return JSON.stringify({ state: App.loginState, error: App.loginError, url: App.loginUrl, certificate: App.pendingCertificate,
                                    insecureServer: App.insecureServer, link: App.pendingLink,
                                    accounts: App.accounts, session: App.session ? App.session.accountId : "",
                                    signedOut: App.session ? App.session.signedOut : false })
        },
        "sv-trust": argument => { App.trustPendingCertificate(); return "trusting" },
        "sv-accept-insecure": argument => { App.acceptInsecureServer(); return "accepted" },
        "sv-login-link": argument => String(App.loginWithLink(argument)),
        "sv-login-link-confirm": argument => { App.confirmLinkLogin(); return "confirmed" },
        "sv-switch-account": argument => { App.switchAccount(argument); return "switched" },
        "sv-remove-account": argument => { App.removeAccount(argument); return "removed" },
        "sv-desktop-client": argument => {
            return JSON.stringify({ accounts: App.desktopClientAccounts,
                                                          folders: App.session ? App.session.desktopClientFolders : [] })
        },

        // memory-perf: drags a sidebar row by some rows ("sidebar-drag memories -2"), as the mouse would.
        "sidebar-drag": argument => {
            const parts = argument.split(" ")
            const column = AppWindow.mainView && AppWindow.mainView.sidebar ? AppWindow.mainView.sidebar.rowsColumn : null
            if (!column) return "no sidebar"
            for (let i = 0; i < column.children.length; ++i) {
                const child = column.children[i]
                if (child.rowId !== parts[0] || !child.dragger)
                    continue
                if (!child.visible)
                    return "error: the row \"" + parts[0] + "\" is not shown (open More first: d8-sidebar utilities on)"
                if (isNaN(parseInt(parts[1])))
                    return "error: sidebar-drag <row> <places>"
                return JSON.stringify({ moved: child.dragger.simulate(parseInt(parts[1])), layout: JSON.parse(AppWindow.mainView.sidebar.layout.toJson()) })
            }
            return "no such row"
        },
        // memory-perf: what pictures take: the active grid's textures, the decoded previews, the footprint.
        "memory-release": argument => { mainWindow.releaseResources(); return "released" },
        "memory-stats": argument => {
            const cache = Qt.createQmlObject("import Nextcloud.Photos; CacheSettingsModel {}", mainWindow)
            cache.session = App.session
            const stats = { grid: AppWindow.activeGrid ? AppWindow.activeGrid.memoryStats() : ({}), decodedBytes: cache.memoryBytes,
                            residentMB: Math.round(PerfProbe.residentBytes() / 1048576) }
            cache.destroy()
            return JSON.stringify(stats)
        },
        // memory-perf: smart offline ("smart-offline-state", "smart-offline-budget off|small|…", "smart-offline-update").
        "smart-offline-state": smartOffline,
        "smart-offline-budget": smartOffline,
        "smart-offline-originals": smartOffline,
        "smart-offline-update": smartOffline,
        "smart-offline-remove": smartOffline,
        "sync-refresh": argument => { if (App.session) App.session.refresh(); return "refreshing" }, // a refresh, not "Sync now"
        // win-verify: the updater (CI installs an older MSI and lets the app upgrade itself from a local feed):
        // `updates` (state), `updates check`, `updates install`.
        "updates": argument => {
            if (argument === "check") Updates.checkNow()
            else if (argument === "install") Updates.downloadAndInstall()
            return JSON.stringify({ kind: Updates.packageKind, supported: Updates.supported, state: Updates.state,
                                    current: Updates.currentVersion, available: Updates.availableVersion,
                                    canInstall: Updates.canInstall, status: Updates.statusText })
        },

        // d8-quality: accessibility audit, the editable sidebar, motion and performance probes.
        "a11y-audit": argument => AccessibilityAudit.run(mainWindow, argument, true),
        "d8-a11y-on": argument => { AccessibilityAudit.activate(); return "active" },
        "d8-focus-next": argument => { // Tab without a keyboard: moves the focus along the chain and says where it is
            const steps = parseInt(argument) || 1
            let item = mainWindow.activeFocusItem || mainWindow.contentItem
            for (let i = 0; i < steps; ++i)
                item = item.nextItemInFocusChain(true)
            if (item) item.forceActiveFocus(Qt.TabFocusReason)
            return item ? String(item) + " " + (item.text || item.Accessible.name || "") : "none"
        },
        "d8-focus": argument => { const f = mainWindow.activeFocusItem; return f ? String(f) + " " + (f.text || f.Accessible.name || "") : "none" },
        "d8-sidebar": argument => {
            const sidebar = AppWindow.mainView ? AppWindow.mainView.sidebar : null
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
        },
        // Performance (SPEC §10): the cold start, frame times while scrolling, memory.
        "d8-perf": argument => JSON.stringify({
            firstGridMs: Math.round(PerfProbe.firstGridMs), uptimeMs: Math.round(PerfProbe.uptimeMs()),
            residentMB: Math.round(PerfProbe.residentBytes() / 1048576), frames: d8Frames,
            count: AppWindow.activeGrid && AppWindow.activeGrid.model ? AppWindow.activeGrid.model.count : -1,
            zoom: AppWindow.activeGrid ? AppWindow.activeGrid.zoomLevel : -1, columns: AppWindow.activeGrid ? AppWindow.activeGrid.columns : -1 }),
        "d8-scroll": argument => { // "<pixels per second> <seconds>": scrolls the grid down (and up again at the end), recording frames
            if (!AppWindow.activeGrid)
                return "no grid"
            const parts = argument.split(" ")
            const speed = parseFloat(parts[0]) || 2000
            const seconds = parseFloat(parts[1]) || 5
            const flick = AppWindow.activeGrid.parent.parent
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
        },
        "d8-cache-limit": argument => { // bytes (0: automatic); the perf profile keeps its linked previews with a large limit
            const model = Qt.createQmlObject("import Nextcloud.Photos; CacheSettingsModel {}", mainWindow)
            model.session = App.session
            model.setLimit(parseFloat(argument) || 0)
            const limit = model.limitBytes
            model.destroy()
            return String(limit)
        }
    })

    function smartOffline(argument, name) {
        const smart = Qt.createQmlObject("import Nextcloud.Photos; SmartOfflineModel {}", mainWindow)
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

    // d8-quality: the performance probe's scroll (constant speed, as a steady wheel or touchpad scroll) and its result.
    property var d8Frames: ({})
    readonly property NumberAnimation d8ScrollAnimation: NumberAnimation {
        property: "contentY"
        easing.type: Easing.Linear
        onFinished: automation.d8Frames = JSON.parse(PerfProbe.stopRecording())
    }
}
