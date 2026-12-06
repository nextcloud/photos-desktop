// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// Automation (see Automation.qml): the commands that drive what lies over the pages — the viewer, the editor, films,
/// Settings, links and public albums, Discover, the ambient features and the window's dialogs. Overlays.qml loads this
/// only when automation is on and names its parts; the table is added to AutomationRegistry.
QtObject {
    id: automation

    // The parts of Overlays.qml (the four loaders: of the viewer, the editor, the film player and the Settings window).
    required property var viewer
    required property MotionViewerZoom viewerZoom
    required property var editorLoader
    required property var filmLoader
    required property var settingsWindow
    required property LinkHandler linkHandler
    required property DiscoverServices discover
    required property AmbientServices ambient
    required property TagsDialog tagsDialog
    required property NewAlbumDialog newAlbumDialog
    required property Dialog deleteDialog
    required property AboutDialog aboutDialog

    Component.onCompleted: AutomationRegistry.register(commands)

    /// testdata: silent variants of `film` and `film-years` (never play sound on a Mac in use): no music and muted
    /// before anything loads.
    function quietFilm(command, argument) {
        const result = AutomationRegistry.run(command, argument)
        if (filmLoader.item) {
            filmLoader.item.film.soundtrack = "none"
            filmLoader.item.film.muted = true
        }
        return result
    }

    readonly property var commands: ({
        // win-shell: what a drag of the selection (or the viewer's photo) carries (`drag-data [virtual|files]`; SPEC §6.4).
        "drag-data": argument => {
            const ids = viewer.active ? [viewer.item.currentFileId] : (AppWindow.activeGrid ? AppWindow.activeGrid.selectedFileIds() : [])
            return JSON.stringify(PhotoDrag.describe(App.session, ids, argument))
        },
        // share-offline: links, sharing, offline files.
        "open": argument => linkHandler.open(argument) ? "handled" : "not a link",
        "public-state": argument => {
            const w = linkHandler.publicWindows[linkHandler.publicWindows.length - 1]
            return w ? w.automationState() : "no window"
        },
        "public-viewer": argument => {
            const w = linkHandler.publicWindows[linkHandler.publicWindows.length - 1]
            if (w) w.openViewer(parseInt(argument) || 0)
            return w ? "opened" : "no window"
        },
        "public-screenshot": argument => {
            const w = linkHandler.publicWindows[linkHandler.publicWindows.length - 1]
            if (!w)
                return "no window"
            w.contentItem.grabToImage(result => result.saveToFile(argument))
            return "grabbing"
        },
        "accept-dialog": argument => {
            // The public link dialog's Open button.
            const d = linkHandler.publicLinkDialog
            if (d.opened) { d.accept(); return "accepted" }
            return "no dialog"
        },
        // Editing (D5)
        "edit": argument => {
            if (argument.startsWith("id:"))
                Navigator.openEditor(parseInt(argument.substring(3)))
            else if (argument.length > 0 && AppWindow.activeGrid && AppWindow.activeGrid.model)
                Navigator.openEditor(AppWindow.activeGrid.model.fileIdAt(parseInt(argument)))
            else if (AppWindow.selection.editTargets.length > 0)
                Navigator.openEditor(AppWindow.selection.editTargets[0])
            return editorLoader.active ? String(editorLoader.fileId) : "no photo"
        },
        "edit-tab": argument => { if (editorLoader.item) editorLoader.item.tab = parseInt(argument) || 0; return "ok" },
        "edit-set": argument => {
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
        },
        "edit-rotate": argument => { if (editorLoader.item) editorLoader.item.model.rotate(argument !== "left"); return "ok" },
        "edit-original": argument => { if (editorLoader.item) editorLoader.item.model.showOriginal = argument === "1"; return "ok" },
        "edit-undo": argument => { if (editorLoader.item) editorLoader.item.model.undo(); return "ok" },
        "edit-done": argument => { if (editorLoader.item) editorLoader.item.done(); return "ok" },
        "edit-cancel": argument => { if (editorLoader.item) editorLoader.active = false; return "ok" },
        "edit-tool": argument => { // edit2: by name (adjust, crop, remove, presets, filters, curves, color, masks, raw, live)
            if (!editorLoader.item) return "no editor"
            const i = editorLoader.item.tools.indexOf(argument)
            if (i >= 0) editorLoader.item.tab = i
            return i >= 0 ? "ok" : "no tool"
        },
        "edit-mask": argument => { if (editorLoader.item) editorLoader.item.model.addMask(argument); return "ok" }, // edit2
        "edit-preset": argument => { if (editorLoader.item) editorLoader.item.model.applyPreset(argument); return "ok" }, // edit2
        "edit-live": argument => { if (editorLoader.item) editorLoader.item.model.liveEffect = argument; return "ok" }, // edit2
        "edit-remove": argument => { // edit2: "x1,y1 x2,y2 … radius" in fractions of the shown photo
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
        },
        "edit-save-preset": argument => editorLoader.item ? editorLoader.item.model.saveLookAsPreset(argument) : "no editor", // edit2
        "edit-gpu": argument => editorLoader.item ? String(editorLoader.item.model.gpuShowing) : "no editor", // edit2
        "edit-json": argument => editorLoader.item ? editorLoader.item.model.recipeJson() : App.session.edits.recipeJson(parseInt(argument)),
        "edit-state": argument => {
            return editorLoader.item ? JSON.stringify({ ready: editorLoader.item.model.ready, history: editorLoader.item.model.history,
                                                                       modified: editorLoader.item.model.modified }) : "no editor"
        },
        "video": argument => viewer.active && viewer.item ? viewer.item.videoState() : "no viewer",
        // testdata: Live Photo motion in the viewer.
        "viewer-gpu": argument => viewer.active && viewer.item ? viewer.item.gpuState() : "no viewer", // media-finish
        "live-play": argument => viewer.active && viewer.item ? String(viewer.item.playLive()) : "no viewer",
        "live-state": argument => viewer.active && viewer.item ? viewer.item.liveState() : "no viewer",
        // Discover (memories, search, palette, app lock, notifications).
        "palette": argument => { discover.commandPalette.openWith(argument); return "opened" },
        "close-palette": argument => { discover.commandPalette.close(); return "closed" },
        "notifications-fetch": argument => { discover.notifications.fetchNow(); return discover.notifications.mode },
        "desktop-search": argument => discover.desktopSearch.searchTitles(argument).join(" | "),
        // delight-a: photo of the day, wallpaper, photo frame, add from phone, look, guest mode.
        "frame": argument => { ambient.openFrame(argument.split(" ")[0] || "favorites", argument.split(" ").slice(1).join(" "), ""); return "opened" },
        "frame-page": argument => { Commands.all.photoFrame.trigger(); return ambient.frameOpen ? "opened" : "closed" },
        "frame-state": argument => ambient.frameWindow ? ambient.frameWindow.automationState() : "no frame",
        "frame-close": argument => { ambient.closeFrame(); return "closed" },
        "frame-screenshot": argument => {
            if (!ambient.frameWindow)
                return "no frame"
            ambient.frameWindow.contentItem.grabToImage(result => result.saveToFile(argument))
            return "grabbing"
        },
        "phone-state": argument => {
            const c = ambient.phoneDialog.controller
            return JSON.stringify({ state: c.state, error: c.error, url: c.url, token: c.token, folder: c.folder, shareId: c.shareId(),
                                    arrivals: c.arrivals, last: c.lastArrival, album: c.albumId })
        },
        "phone-close": argument => { ambient.phoneDialog.close(); return "closed" },
        "guest-dialog": argument => {
            if (argument === "close") { ambient.guestStartDialog.close(); return "closed" }
            Commands.all.guestMode.trigger()
            return "opened"
        },
        "guest-state": argument => ambient.guestWindow ? ambient.guestWindow.automationState() : JSON.stringify({ active: GuestMode.active }),
        "guest-viewer": argument => { if (ambient.guestWindow) ambient.guestWindow.openViewer(parseInt(argument) || 0); return "opened" },
        "guest-screenshot": argument => {
            if (!ambient.guestWindow)
                return "no guest window"
            ambient.guestWindow.contentItem.grabToImage(result => result.saveToFile(argument))
            return "grabbing"
        },
        "close-dialog": argument => { tagsDialog.close(); return "closed" },
        // linux-polish: closes the window's own dialogs between screenshots.
        "close-popups": argument => {
            [tagsDialog, newAlbumDialog, deleteDialog, aboutDialog].forEach(d => d.close())
            discover.commandPalette.close()
            return "closed"
        },
        "tags-toggle": argument => {
            const id = parseInt(argument)
            tagsDialog.setState(id, tagsDialog.stateOf(id) === Qt.Checked ? Qt.Unchecked : Qt.Checked)
            return String(tagsDialog.stateOf(id))
        },
        "tags-create": argument => { tagsDialog.create(argument); return "creating" },
        "tags-ok": argument => { tagsDialog.accept(); return "applied" },
        // testdata: silent variants (never play sound on a Mac in use): no music and muted before anything loads.
        "film-quiet": argument => quietFilm("film", argument),
        "film-years-quiet": argument => quietFilm("film-years", argument),
        "film-state": argument => filmLoader.item ? filmLoader.item.automationState() : "no film",
        "film-segments": argument => {
            if (!filmLoader.item)
                return "no film"
            const f = filmLoader.item.film
            const list = []
            for (let i = 0; i < f.segmentCount; ++i) {
                const s = f.segment(i)
                list.push(s.kind + (s.shotKind && s.shotKind !== "photo" ? ":" + s.shotKind : "") + "@" + s.start.toFixed(1)) // testdata: video/live
            }
            return list.join(" ")
        },
        "film-seek": argument => { if (filmLoader.item) filmLoader.item.film.seek(parseFloat(argument) || 0); return "sought" },
        "film-pause": argument => { if (filmLoader.item) filmLoader.item.film.pause(); return "paused" },
        "film-play": argument => { if (filmLoader.item) filmLoader.item.film.play(); return "playing" },
        "film-next": argument => { if (filmLoader.item) filmLoader.item.film.next(); return "next" },
        "film-style": argument => { if (filmLoader.item) filmLoader.item.film.style = argument; return "styled" },
        "film-music": argument => { if (filmLoader.item) filmLoader.item.film.soundtrack = argument; return "music" },
        "film-choose-music": argument => { if (filmLoader.item) { filmLoader.item.film.muted = true; filmLoader.item.film.chooseMusic(App.fileUrl(argument)) } return "choosing" }, // media-finish (stays muted)
        "film-music-menu": argument => { if (filmLoader.item) filmLoader.item.openMusicMenu(); return "opened" }, // media-finish
        "film-motion": argument => { if (filmLoader.item) filmLoader.item.film.reduceMotion = argument === "reduce"; return "motion" },
        "film-chrome": argument => { if (filmLoader.item) filmLoader.item.chromeVisible = argument !== "off"; return "chrome" },
        "film-export": argument => {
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
        },
        "film-close": argument => { filmLoader.active = false; return "closed" },
        "settings-page": argument => { Navigator.openSettings(); if (settingsWindow.item) settingsWindow.item.page = argument; return "shown" },
        "sv-notifications": argument => JSON.stringify({ mode: discover.notifications.mode, features: App.session ? App.session.features : {} }),
        "d8-motion": argument => JSON.stringify({ reduced: Motion.reduced, fast: Motion.fast, normal: Motion.normal, slow: Motion.slow,
                                                  zoomRunning: viewerZoom.running })
    })
}
