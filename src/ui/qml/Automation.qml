// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// Automation for screenshots and UI smoke tests (see main.cpp; debug builds or NCP_AUTOMATION=1): the commands behind
/// `automation(name, argument)` of the main window (Main.qml), which hands them to run(). Main.qml's ids are not visible
/// here: the window's properties and functions are reached through `app`, its other parts through `ui`.
QtObject {
    id: automation

    /// The main window (Main.qml): activeGrid, mainView, navigate(), openViewer(), commands, organize, cull, …
    required property var app
    /// The parts of the window Main.qml exports for the commands: viewer, editorLoader, filmLoader, tagsDialog, …
    required property var ui

    /// One command: its answer, "unknown command" when nobody knows it.
    function run(name, argument) {
        switch (name) {
        case "navigate": {
            const parts = argument.split(" ")
            const args = {}
            if (parts.length > 1)
                args[parts[0] === "album" ? "albumId" : parts[0] === "place" ? "name" : parts[0] === "smartAlbum" ? "smartAlbumId"
                     : parts[0] === "search" ? "text" : "kind"] = parts.slice(1).join(" ")
            app.navigate(parts[0], args)
            return "navigated"
        }
        case "viewer":
            if (app.activeGrid && app.activeGrid.model) {
                app.openViewer(app.activeGrid.model, parseInt(argument) || 0)
                return "opened"
            }
            return "no grid"
        case "close-viewer": app.closeViewer(); return "closed"
        case "info": app.infoVisible = !app.infoVisible; return String(app.infoVisible)
        case "select": if (app.activeGrid) app.activeGrid.selectIndex(parseInt(argument) || 0); return String(app.selectionCount)
        case "select-all": if (app.activeGrid) app.activeGrid.selectAll(); return String(app.selectionCount)
        case "zoom-in": if (app.activeGrid) app.activeGrid.zoomIn(); return app.activeGrid ? String(app.activeGrid.zoomLevel) : ""
        case "zoom-out": if (app.activeGrid) app.activeGrid.zoomOut(); return app.activeGrid ? String(app.activeGrid.zoomLevel) : ""
        case "scroll": if (app.activeGrid) app.activeGrid.scrollToFraction(parseFloat(argument) || 0); return "scrolled"
        case "settings": if (argument) app.openSettingsPage(argument); else app.openSettings(); return "opened"
        case "resize": { const wh = argument.split("x"); app.width = parseInt(wh[0]); app.height = parseInt(wh[1]); return "resized" }
        case "geometry": {
            if (!app.activeGrid)
                return "no grid"
            const p = app.activeGrid.mapToItem(null, 0, 0)
            return JSON.stringify({ x: p.x, y: p.y, w: app.activeGrid.width, h: app.activeGrid.height, columns: app.activeGrid.columns,
                                    window: [app.width, app.height] })
        }
        // Manual upload and the local viewer (feat/qt-upload).
        case "upload": return String(app.uploadController.uploadUrls(argument.split("|"), app.uploadController.currentAlbumId()))
        case "upload-album": { const parts = argument.split("|"); return String(Uploads.uploadToAlbumNamed(parts.slice(1), parts[0])) }
        case "transfers": app.uploadController.showTransfers(null); return JSON.stringify({ count: Uploads.count, running: Uploads.running, summary: Uploads.summary })
        case "open-local": app.uploadController.openLocal([argument]); return "opened"
        // win-shell: the local viewer's Live/rotate/Show in Library (`local state|live|rotate right|…`) and what a drag of
        // the selection (or the viewer's photo) carries (`drag-data [virtual|files]`; SPEC-2026-11-27 §8.5, SPEC §6.4).
        case "local": { const v = app.uploadController.localViewerItem(); return v ? v.automation(argument) : "no local viewer" }
        case "upload-request": return JSON.stringify({ pending: UploadRouter.pendingCount, dialog: app.uploadController.uploadDialogRequest() })
        case "drag-data": {
            const ids = ui.viewer.active ? [ui.viewer.item.currentFileId] : (app.activeGrid ? app.activeGrid.selectedFileIds() : [])
            return JSON.stringify(PhotoDrag.describe(App.session, ids, argument))
        }
        // capture: upload dialog, folder browser, backup in the Library, free up space (`capture <command> [argument]`).
        case "capture": return app.uploadController.captureAutomation(argument)
        case "close-local": app.uploadController.closeLocal(); return "closed"
        case "cancel-uploads": Uploads.cancelAll(); return "cancelled"
        case "retry-uploads": Uploads.retryFailed(); for (let i = 0; i < Uploads.count; ++i) Uploads.retry(i); return "retried"
        case "local-info": app.uploadController.toggleLocalInfo(); return "toggled"
        // Backup and device import (D3)
        case "backup-settings": app.openSettingsPage("backup"); return "opened"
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
        case "close-window": Qt.callLater(app.close); return "closing"
        case "backup-confirm": Backup.confirmFirstRun(); return "confirmed"
        case "backup-now": Backup.backUpNow(); return "started"
        case "import-start": {
            const parts = argument.split("|")
            Backup.startImport(parts[0] || "", parts[1] || "", parts[2] === "delete", "")
            return "importing"
        }
        // share-offline: links, sharing, offline files.
        case "open": return ui.linkHandler.open(argument) ? "handled" : "not a link"
        case "share":
            if (app.mainView && app.mainView.stack.currentItem && app.mainView.stack.currentItem.openShareDialog) {
                app.mainView.stack.currentItem.openShareDialog()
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
        case "offline-selection": App.session.offline.pinSelection(app.activeGrid.selectedFileIds()); return "pinned"
        case "offline-state":
            return JSON.stringify({ pinned: App.session.offline.pinned, files: App.session.offline.fileCount,
                                    bytes: App.session.offline.totalBytes, status: App.session.offline.statusText })
        case "local-copy": return App.session.localCopy(parseInt(argument))
        case "public-state": {
            const w = ui.linkHandler.publicWindows[ui.linkHandler.publicWindows.length - 1]
            return w ? w.automationState() : "no window"
        }
        case "public-viewer": {
            const w = ui.linkHandler.publicWindows[ui.linkHandler.publicWindows.length - 1]
            if (w) w.openViewer(parseInt(argument) || 0)
            return w ? "opened" : "no window"
        }
        case "public-screenshot": {
            const w = ui.linkHandler.publicWindows[ui.linkHandler.publicWindows.length - 1]
            if (!w)
                return "no window"
            w.contentItem.grabToImage(result => result.saveToFile(argument))
            return "grabbing"
        }
        case "accept-dialog": {
            // The public link dialog's Open button.
            const d = ui.linkHandler.publicLinkDialog
            if (d.opened) { d.accept(); return "accepted" }
            return "no dialog"
        }
        // Editing (D5)
        case "edit": {
            if (argument.startsWith("id:"))
                app.openEditor(parseInt(argument.substring(3)))
            else if (argument.length > 0 && app.activeGrid && app.activeGrid.model)
                app.openEditor(app.activeGrid.model.fileIdAt(parseInt(argument)))
            else if (app.editTargets.length > 0)
                app.openEditor(app.editTargets[0])
            return ui.editorLoader.active ? String(ui.editorLoader.fileId) : "no photo"
        }
        case "edit-tab": if (ui.editorLoader.item) ui.editorLoader.item.tab = parseInt(argument) || 0; return "ok"
        case "edit-set": {
            const parts = argument.split(" ")
            if (!ui.editorLoader.item) return "no editor"
            if (parts[0] === "filter") ui.editorLoader.item.model.filter = parts[1]
            else if (parts[0] === "aspect") ui.editorLoader.item.model.setAspect(parts[1])
            else if (parts[0] === "auto") ui.editorLoader.item.model.autoEnhance = parts[1] === "1"
            else if (parts[0] === "curve") {
                const m = ui.editorLoader.item.model
                m.beginChange(); m.addCurvePoint(0, parseFloat(parts[1]), parseFloat(parts[2])); m.endChange("Curves")
            }
            else ui.editorLoader.item.model.setValue(parts[0], parseFloat(parts[1]))
            return "ok"
        }
        case "edit-rotate": if (ui.editorLoader.item) ui.editorLoader.item.model.rotate(argument !== "left"); return "ok"
        case "edit-original": if (ui.editorLoader.item) ui.editorLoader.item.model.showOriginal = argument === "1"; return "ok"
        case "edit-undo": if (ui.editorLoader.item) ui.editorLoader.item.model.undo(); return "ok"
        case "edit-done": if (ui.editorLoader.item) ui.editorLoader.item.done(); return "ok"
        case "edit-cancel": if (ui.editorLoader.item) ui.editorLoader.active = false; return "ok"
        case "edit-tool": { // edit2: by name (adjust, crop, remove, presets, filters, curves, color, masks, raw, live)
            if (!ui.editorLoader.item) return "no editor"
            const i = ui.editorLoader.item.tools.indexOf(argument)
            if (i >= 0) ui.editorLoader.item.tab = i
            return i >= 0 ? "ok" : "no tool"
        }
        case "edit-mask": if (ui.editorLoader.item) ui.editorLoader.item.model.addMask(argument); return "ok" // edit2
        case "edit-preset": if (ui.editorLoader.item) ui.editorLoader.item.model.applyPreset(argument); return "ok" // edit2
        case "edit-live": if (ui.editorLoader.item) ui.editorLoader.item.model.liveEffect = argument; return "ok" // edit2
        case "edit-remove": { // edit2: "x1,y1 x2,y2 … radius" in fractions of the shown photo
            if (!ui.editorLoader.item) return "no editor"
            const parts = argument.split(" ")
            const m = ui.editorLoader.item.model
            const r = parseFloat(parts[parts.length - 1])
            for (let i = 0; i < parts.length - 1; ++i) {
                const xy = parts[i].split(",")
                if (i === 0) m.beginRemoval(Qt.point(parseFloat(xy[0]), parseFloat(xy[1])), r)
                else m.extendRemoval(Qt.point(parseFloat(xy[0]), parseFloat(xy[1])))
            }
            m.endRemoval()
            return String(m.removalCount)
        }
        case "edit-save-preset": return ui.editorLoader.item ? ui.editorLoader.item.model.saveLookAsPreset(argument) : "no editor" // edit2
        case "presets": return JSON.stringify(App.session.edits.presets.presets) // edit2
        case "preset-delete": App.session.edits.presets.remove(argument); return "ok" // edit2
        case "apply-preset": { // edit2: "<preset id>" on the selection
            App.session.edits.presets.applyToPhotos(argument, app.editTargets)
            return String(app.editTargets.length)
        }
        case "edit-gpu": return ui.editorLoader.item ? String(ui.editorLoader.item.model.gpuShowing) : "no editor" // edit2
        case "edit-json": return ui.editorLoader.item ? ui.editorLoader.item.model.recipeJson() : App.session.edits.recipeJson(parseInt(argument))
        case "edit-revert": App.session.edits.revert(parseInt(argument)); return "ok"
        case "edit-refresh": App.session.edits.refresh(true); return "ok"
        case "edit-command": if (app.commands[argument] && app.commands[argument].enabled) { app.commands[argument].trigger(); return "triggered" } return "disabled"
        case "edit-apply": App.session.edits.applyToFile(parseInt(argument)); return "ok"
        case "edit-copy-file": App.session.edits.saveAsCopy(parseInt(argument)); return "ok"
        case "edit-restore": App.session.edits.restoreOriginal(parseInt(argument)); return "ok"
        case "edit-state": return ui.editorLoader.item ? JSON.stringify({ ready: ui.editorLoader.item.model.ready, history: ui.editorLoader.item.model.history,
                                                                       modified: ui.editorLoader.item.model.modified }) : "no editor"
        // core-finish: sync, viewer video state, diagnostics export
        case "sync": if (App.session) App.session.syncNow(); return "syncing"
        case "command": if (app.commands[argument]) { app.commands[argument].trigger(); return "triggered" } return "no such command"
        case "video": return ui.viewer.active && ui.viewer.item ? ui.viewer.item.videoState() : "no viewer"
        // testdata: Live Photo motion in the viewer.
        case "viewer-gpu": return ui.viewer.active && ui.viewer.item ? ui.viewer.item.gpuState() : "no viewer" // media-finish
        case "live-play": return ui.viewer.active && ui.viewer.item ? String(ui.viewer.item.playLive()) : "no viewer"
        case "live-state": return ui.viewer.active && ui.viewer.item ? ui.viewer.item.liveState() : "no viewer"
        case "export-diagnostics": return Diagnostics.exportTo(argument) ? "exporting" : "failed"
        case "diagnostics": return JSON.stringify({ available: Diagnostics.available, keepLog: Diagnostics.keepLog, policy: App.policy })
        case "adjust-date": app.adjustDate(app.activeGrid ? app.activeGrid.selectedFileIds() : []); return "opened"
        case "adjust-location": app.adjustLocation(app.activeGrid ? app.activeGrid.selectedFileIds() : []); return "opened"
        case "metadata": return String(ui.metadataDialogs.automation(argument, app.activeGrid ? app.activeGrid.selectedFileIds() : []))
        case "page": {
            const current = app.mainView && app.mainView.stack.currentItem
            return current && current.automation ? String(current.automation(argument)) : "no page automation"
        }
        // Discover (memories, search, palette, app lock, notifications).
        case "palette": ui.discover.commandPalette.openWith(argument); return "opened"
        case "open-memory": {
            const page = app.mainView ? app.mainView.stack.currentItem : null
            if (!page || !page.memoryModel)
                return "no memories page"
            page.open(page.memoryModel.get(parseInt(argument) || 0))
            return "opened"
        }
        case "close-palette": ui.discover.commandPalette.close(); return "closed"
        case "search": app.navigate("search", { text: argument }); return "searching"
        case "search-submit": app.navigate("search", { text: argument, submit: true }); return "submitted"
        case "search-suggest": {
            const page = app.mainView ? app.mainView.stack.currentItem : null
            if (!page || !page.isSearchPage)
                return "no search page"
            page.search.addSuggestion(parseInt(argument) || 0)
            return JSON.stringify(page.search.chips.map(c => c.label))
        }
        case "search-state": {
            const page = app.mainView ? app.mainView.stack.currentItem : null
            if (!page || !page.isSearchPage)
                return "no search page"
            return JSON.stringify({ chips: page.search.chips.map(c => c.label), suggestions: page.search.suggestions.map(c => c.label),
                                    understood: page.search.understood.map(c => c.label), query: page.search.queryKey })
        }
        case "save-smart-album": {
            const page = app.mainView ? app.mainView.stack.currentItem : null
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
        case "notifications-fetch": ui.discover.notifications.fetchNow(); return ui.discover.notifications.mode
        case "desktop-search": return ui.discover.desktopSearch.searchTitles(argument).join(" | ")
        // delight-a: photo of the day, wallpaper, photo frame, add from phone, look, guest mode.
        case "frame": ui.ambient.openFrame(argument.split(" ")[0] || "favorites", argument.split(" ").slice(1).join(" "), ""); return "opened"
        case "frame-page": app.commands.photoFrame.trigger(); return ui.ambient.frameOpen ? "opened" : "closed"
        case "frame-state": return ui.ambient.frameWindow ? ui.ambient.frameWindow.automationState() : "no frame"
        case "frame-close": ui.ambient.closeFrame(); return "closed"
        case "frame-screenshot":
            if (!ui.ambient.frameWindow)
                return "no frame"
            ui.ambient.frameWindow.contentItem.grabToImage(result => result.saveToFile(argument))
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
        case "phone": app.commands.addFromPhone.trigger(); return "opened"
        case "phone-state": {
            const c = ui.ambient.phoneDialog.controller
            return JSON.stringify({ state: c.state, error: c.error, url: c.url, token: c.token, folder: c.folder, shareId: c.shareId(),
                                    arrivals: c.arrivals, last: c.lastArrival, album: c.albumId })
        }
        case "phone-close": ui.ambient.phoneDialog.close(); return "closed"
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
            if (argument === "close") { ui.ambient.guestStartDialog.close(); return "closed" }
            app.commands.guestMode.trigger()
            return "opened"
        case "guest-end": GuestMode.requestEnd(); return String(GuestMode.active)
        case "guest-pin": GuestMode.endWithPin(argument); return "checking"
        case "guest-state": return ui.ambient.guestWindow ? ui.ambient.guestWindow.automationState() : JSON.stringify({ active: GuestMode.active })
        case "guest-viewer": if (ui.ambient.guestWindow) ui.ambient.guestWindow.openViewer(parseInt(argument) || 0); return "opened"
        case "guest-screenshot":
            if (!ui.ambient.guestWindow)
                return "no guest window"
            ui.ambient.guestWindow.contentItem.grabToImage(result => result.saveToFile(argument))
            return "grabbing"
        case "state":
            return JSON.stringify({ session: !!App.session, login: App.loginState, loginError: App.loginError, sync: App.session ? App.session.syncText : "",
                                    count: app.activeGrid && app.activeGrid.model ? app.activeGrid.model.count : -1,
                                    summary: App.session ? App.session.summary : {} })
        // Discover: open a tag, person or folder; what the map shows.
        case "open-tag":
        case "open-person":
        case "open-folder": {
            const target = name === "open-tag" ? "tags" : name === "open-person" ? "people" : "folders"
            app.navigate(target)
            const page = app.mainView ? app.mainView.stack.currentItem : null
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
            if (!app.activeGrid || app.activeGrid.selectionCount === 0)
                return "no selection"
            app.openTags(app.activeGrid.selectedFileIds())
            return "opened"
        case "close-dialog": ui.tagsDialog.close(); return "closed"
        // linux-polish: closes the window's own dialogs between screenshots.
        case "close-popups":
            [ui.tagsDialog, ui.newAlbumDialog, ui.deleteDialog, ui.aboutDialog].forEach(d => d.close())
            ui.discover.commandPalette.close()
            return "closed"
        // linux-polish: the Linux integrations (file-manager hooks, header bar) without a mouse.
        case "shell-install":
            return String(argument === "dolphin" ? ShellIntegration.installDolphinServiceMenu() : ShellIntegration.installNautilusScript())
        case "shell-remove":
            return String(argument === "dolphin" ? ShellIntegration.removeDolphinServiceMenu() : ShellIntegration.removeNautilusScript())
        case "csd-state":
            return JSON.stringify({ enabled: Csd.enabled, rounded: Csd.roundedCorners, start: Csd.startButtons, end: Csd.endButtons,
                                    source: Csd.layoutSource, flags: app.flags, visibility: app.visibility })
        case "tags-toggle": {
            const id = parseInt(argument)
            ui.tagsDialog.setState(id, ui.tagsDialog.stateOf(id) === Qt.Checked ? Qt.Unchecked : Qt.Checked)
            return String(ui.tagsDialog.stateOf(id))
        }
        case "tags-create": ui.tagsDialog.create(argument); return "creating"
        case "tags-ok": ui.tagsDialog.accept(); return "applied"
        case "map-open": {
            const page = app.mainView ? app.mainView.stack.currentItem : null
            if (!page || !page.clusterModel)
                return "no map"
            const c = page.clusterModel.get(parseInt(argument) || 0)
            page.openCluster(c.regionKey, c.cover, c.count)
            return "opened " + c.count
        }
        // photographer: culling, compare, similar photos, Insights, "Edit in…" (CullServices.automation).
        case "cull": return app.cull.automation(argument)
        // Films: play, drive and export memory films.
        case "film": {
            const page = app.mainView ? app.mainView.stack.currentItem : null
            if (page && page.memoryModel)
                app.playFilm(page.memoryModel.get(parseInt(argument) || 0))
            else if (page && page.memoryId !== undefined && page.fileIds)
                app.playFilm({ memoryId: page.memoryId, title: page.memoryTitle, subtitle: page.memorySubtitle, fileIds: page.fileIds })
            else
                return "no memory"
            return "playing"
        }
        case "film-years": app.playThroughTheYears(argument); return "playing"
        // testdata: the memories of the Memories page in front, "index: title · subtitle (n items)".
        case "memories-list": {
            const page = app.mainView ? app.mainView.stack.currentItem : null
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
            const result = run(name === "film-quiet" ? "film" : "film-years", argument)
            if (ui.filmLoader.item) {
                ui.filmLoader.item.film.soundtrack = "none"
                ui.filmLoader.item.film.muted = true
            }
            return result
        }
        case "film-state": return ui.filmLoader.item ? ui.filmLoader.item.automationState() : "no film"
        case "film-segments": {
            if (!ui.filmLoader.item)
                return "no film"
            const f = ui.filmLoader.item.film
            const list = []
            for (let i = 0; i < f.segmentCount; ++i) {
                const s = f.segment(i)
                list.push(s.kind + (s.shotKind && s.shotKind !== "photo" ? ":" + s.shotKind : "") + "@" + s.start.toFixed(1)) // testdata: video/live
            }
            return list.join(" ")
        }
        case "film-seek": if (ui.filmLoader.item) ui.filmLoader.item.film.seek(parseFloat(argument) || 0); return "sought"
        case "film-pause": if (ui.filmLoader.item) ui.filmLoader.item.film.pause(); return "paused"
        case "film-play": if (ui.filmLoader.item) ui.filmLoader.item.film.play(); return "playing"
        case "film-next": if (ui.filmLoader.item) ui.filmLoader.item.film.next(); return "next"
        case "film-style": if (ui.filmLoader.item) ui.filmLoader.item.film.style = argument; return "styled"
        case "film-music": if (ui.filmLoader.item) ui.filmLoader.item.film.soundtrack = argument; return "music"
        case "film-choose-music": if (ui.filmLoader.item) { ui.filmLoader.item.film.muted = true; ui.filmLoader.item.film.chooseMusic(App.fileUrl(argument)) } return "choosing" // media-finish (stays muted)
        case "film-music-menu": if (ui.filmLoader.item) ui.filmLoader.item.openMusicMenu(); return "opened" // media-finish
        case "film-motion": if (ui.filmLoader.item) ui.filmLoader.item.film.reduceMotion = argument === "reduce"; return "motion"
        case "film-chrome": if (ui.filmLoader.item) ui.filmLoader.item.chromeVisible = argument !== "off"; return "chrome"
        case "film-export": {
            // "<path>|<720|1080>|<h264|hevc>": exports the film playing to a file.
            if (!ui.filmLoader.item)
                return "no film"
            const parts = argument.split("|")
            if (parts[1])
                ui.filmLoader.item.exporter.resolution = parseInt(parts[1])
            if (parts[2])
                ui.filmLoader.item.exporter.codec = parts[2]
            ui.filmLoader.item.exporter.start(parts[0] || "")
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
        case "film-close": ui.filmLoader.active = false; return "closed"
        case "year-review": app.navigate("yearReview", { year: parseInt(argument) }); return "opened"
        // delight-b: open its pages; the page in front answers "page <command>".
        case "delight": {
            const parts = argument.split(" ")
            const ids = (parts[1] || "").split(",").filter(x => x.length > 0).map(x => parseInt(x))
            if (parts[0] === "collage")
                return app.openDelightPage("CollagePage.qml", { fileIds: ids }) ? "opened" : "failed"
            if (parts[0] === "postcard")
                return app.openDelightPage("PostcardPage.qml", { fileId: ids[0] }) ? "opened" : "failed"
            if (parts[0] === "sticker")
                return app.openDelightPage("StickerBookPage.qml", { cutFileId: ids[0] }) ? "opened" : "failed"
            app.navigate(parts[0], {})
            return "navigated"
        }
        case "map-tiles": MapSettings.tileUrl = argument.length > 0 ? argument : MapSettings.defaultTileUrl; return MapSettings.tileUrl
        case "places-mode": MapSettings.placesMode = argument; app.navigate("places"); return MapSettings.placesMode
        case "settings-page": app.openSettings(); if (ui.settingsWindow.item) ui.settingsWindow.item.page = argument; return "shown"
        case "map-state": {
            const page = app.mainView ? app.mainView.stack.currentItem : null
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
                                    insecureServer: App.insecureServer, link: App.pendingLink,
                                    accounts: App.accounts, session: App.session ? App.session.accountId : "",
                                    signedOut: App.session ? App.session.signedOut : false })
        case "sv-trust": App.trustPendingCertificate(); return "trusting"
        case "sv-accept-insecure": App.acceptInsecureServer(); return "accepted"
        case "sv-login-link": return String(App.loginWithLink(argument))
        case "sv-login-link-confirm": App.confirmLinkLogin(); return "confirmed"
        case "sv-switch-account": App.switchAccount(argument); return "switched"
        case "sv-remove-account": App.removeAccount(argument); return "removed"
        case "sv-notifications": return JSON.stringify({ mode: ui.discover.notifications.mode, features: App.session ? App.session.features : {} })
        case "sv-desktop-client": return JSON.stringify({ accounts: App.desktopClientAccounts,
                                                          folders: App.session ? App.session.desktopClientFolders : [] })
        }
        // memory-perf: drags a sidebar row by some rows ("sidebar-drag memories -2"), as the mouse would.
        if (name === "sidebar-drag") {
            const parts = argument.split(" ")
            const column = app.mainView && app.mainView.sidebar ? app.mainView.sidebar.rowsColumn : null
            if (!column) return "no sidebar"
            for (let i = 0; i < column.children.length; ++i) {
                const child = column.children[i]
                if (child.rowId === parts[0] && child.dragger)
                    return JSON.stringify({ moved: child.dragger.simulate(parseInt(parts[1])), layout: JSON.parse(app.mainView.sidebar.layout.toJson()) })
            }
            return "no such row"
        }
        // memory-perf: what pictures take: the active grid's textures, the decoded previews, the footprint.
        if (name === "memory-release") { app.releaseResources(); return "released" }
        // memory-perf: smart offline ("smart-offline-state", "smart-offline-budget off|small|…", "smart-offline-update").
        if (name.startsWith("smart-offline-")) {
            const smart = Qt.createQmlObject("import Nextcloud.Photos; SmartOfflineModel {}", app)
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
            const cache = Qt.createQmlObject("import Nextcloud.Photos; CacheSettingsModel {}", app)
            cache.session = App.session
            const stats = { grid: app.activeGrid ? app.activeGrid.memoryStats() : ({}), decodedBytes: cache.memoryBytes,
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
        if (app.organize) {
            const handled = app.organize.automation(name, argument, app.activeGrid ? app.activeGrid.selectedFileIds() : [])
            if (handled !== "unknown")
                return handled
        }
        return "unknown command"
    }

    // d8-quality: the performance probe's scroll (constant speed, as a steady wheel or touchpad scroll) and its result.
    property var d8Frames: ({})
    readonly property NumberAnimation d8ScrollAnimation: NumberAnimation {
        property: "contentY"
        easing.type: Easing.Linear
        onFinished: automation.d8Frames = JSON.parse(PerfProbe.stopRecording())
    }

    // d8-quality: automation of the quality milestone (D8).
    function d8Automation(name, argument) {
        const sidebar = app.mainView ? app.mainView.sidebar : null
        switch (name) {
        case "a11y-audit": return AccessibilityAudit.run(app, argument, true)
        case "d8-a11y-on": AccessibilityAudit.activate(); return "active"
        case "d8-focus-next": { // Tab without a keyboard: moves the focus along the chain and says where it is
            const steps = parseInt(argument) || 1
            let item = app.activeFocusItem || app.contentItem
            for (let i = 0; i < steps; ++i)
                item = item.nextItemInFocusChain(true)
            if (item) item.forceActiveFocus(Qt.TabFocusReason)
            return item ? String(item) + " " + (item.text || item.Accessible.name || "") : "none"
        }
        case "d8-focus": { const f = app.activeFocusItem; return f ? String(f) + " " + (f.text || f.Accessible.name || "") : "none" }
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
        // Performance (SPEC §10): the cold start, frame times while scrolling, memory.
        case "d8-perf":
            return JSON.stringify({ firstGridMs: Math.round(PerfProbe.firstGridMs), uptimeMs: Math.round(PerfProbe.uptimeMs()),
                                    residentMB: Math.round(PerfProbe.residentBytes() / 1048576), frames: d8Frames,
                                    count: app.activeGrid && app.activeGrid.model ? app.activeGrid.model.count : -1,
                                    zoom: app.activeGrid ? app.activeGrid.zoomLevel : -1, columns: app.activeGrid ? app.activeGrid.columns : -1 })
        case "d8-scroll": { // "<pixels per second> <seconds>": scrolls the grid down (and up again at the end), recording frames
            if (!app.activeGrid)
                return "no grid"
            const parts = argument.split(" ")
            const speed = parseFloat(parts[0]) || 2000
            const seconds = parseFloat(parts[1]) || 5
            const flick = app.activeGrid.parent.parent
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
            const model = Qt.createQmlObject("import Nextcloud.Photos; CacheSettingsModel {}", app)
            model.session = App.session
            model.setLimit(parseFloat(argument) || 0)
            const limit = model.limitBytes
            model.destroy()
            return String(limit)
        }
        case "d8-motion": return JSON.stringify({ reduced: Motion.reduced, fast: Motion.fast, normal: Motion.normal, slow: Motion.slow,
                                                  zoomRunning: ui.viewerZoom.running })
        }
        return "unknown"
    }
}
