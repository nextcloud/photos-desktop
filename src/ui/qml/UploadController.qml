// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtCore
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// Manual upload and local files (SPEC §7.16, SPEC-2026-11-27 §8.5, SPEC §6.4): the platform's file dialogs, the transfers view, messages
/// when uploads finish, and the local viewer for files opened from a file manager. One instance in Main.qml
/// (`AppWindow.uploadController`); it fills the window only to host the local viewer.
Item {
    id: controller

    readonly property bool localViewerActive: localViewer.active

    /// The own album on screen, if any: uploads from the toolbar and the menu go there too.
    function currentAlbumId() {
        const view = AppWindow.mainView
        const page = (view && view.stack ? view.stack.currentItem : null) as CollectionPage
        if (page && page.albumId && page.album && !page.album.isShared)
            return page.albumId
        return ""
    }

    function chooseFiles(albumId) {
        fileDialog.albumId = albumId !== undefined ? albumId : currentAlbumId()
        fileDialog.open()
    }

    function chooseFolder(albumId) {
        folderDialog.albumId = albumId !== undefined ? albumId : currentAlbumId()
        folderDialog.open()
    }

    function uploadUrls(urls, albumId) {
        const count = Uploads.upload(urls, albumId || "")
        if (count > 0) {
            const title = albumId ? (App.session.album(albumId).title || "") : ""
            Notifier.showMessage(title.length > 0 ? qsTr("Uploading %n item(s) to “%1”…", "", count).arg(title)
                                                : qsTr("Uploading %n item(s)…", "", count),
                               qsTr("Show"), () => controller.showTransfers(null))
        }
        return count
    }

    /// capture: files from outside the app (a drop, the file manager, the command line) ask first (SPEC-2026-11-27 §8.4).
    function requestUpload(urls, albumId) {
        UploadRouter.request(urls, albumId || "")
    }

    /// Opens the transfers view below `anchor` (a header button, the sidebar's summary), or at the top right.
    function showTransfers(anchor) {
        const overlay = transfers.parent
        let x = overlay.width - transfers.width - 12
        let y = 56
        if (anchor) {
            const p = anchor.mapToItem(overlay, 0, anchor.height)
            x = Math.min(Math.max(8, p.x + anchor.width - transfers.width), overlay.width - transfers.width - 8)
            if (p.x < overlay.width / 3)
                x = Math.min(p.x + anchor.width + 8, overlay.width - transfers.width - 8) // the sidebar: beside it
            y = Math.min(p.y + 4, overlay.height - transfers.height - 8)
            if (p.x < overlay.width / 3)
                y = Math.max(8, Math.min(p.y - transfers.height, overlay.height - transfers.height - 8))
        }
        transfers.x = x
        transfers.y = y
        transfers.open()
    }

    /// Local files from the command line, a file manager or a second launch (`nextcloud-photos FILE…`).
    function openLocal(paths) {
        if (!paths || paths.length === 0)
            return
        transfers.close()
        localViewer.startPath = paths[0]
        localViewer.active = true
        if (localViewer.item)
            localViewer.item.model.path = paths[0]
    }

    function closeLocal() {
        localViewer.active = false
    }

    /// win-shell: the local viewer, for the automation hook (`local …`).
    function localViewerItem() {
        return localViewer.item
    }
    /// win-shell: the request the Upload dialog shows (null when it is closed), for the automation hook.
    function uploadDialogRequest() {
        return uploadDialog.visible ? { count: uploadDialog.request.count, paths: uploadDialog.request.paths } : null
    }

    function toggleLocalInfo() {
        if (localViewer.item) {
            localViewer.item.infoVisible = !localViewer.item.infoVisible
            localViewer.item.showChrome()
        }
    }

    // MARK: Dialogs

    readonly property var mediaPatterns: {
        const suffixes = ["jpg", "jpeg", "png", "heic", "heif", "avif", "webp", "gif", "tif", "tiff", "bmp", "jxl", "dng",
                          "cr2", "cr3", "nef", "arw", "raf", "orf", "rw2", "srw", "pef", "mp4", "mov", "m4v", "webm",
                          "mkv", "3gp", "avi", "mts"]
        const patterns = []
        for (let i = 0; i < suffixes.length; ++i) {
            patterns.push("*." + suffixes[i])
            if (!Theme.isWindows && !Theme.isMac)
                patterns.push("*." + suffixes[i].toUpperCase())
        }
        return patterns.join(" ")
    }

    FileDialog {
        id: fileDialog
        property string albumId: ""
        title: albumId.length > 0 ? qsTr("Upload to Album") : qsTr("Upload Photos")
        fileMode: FileDialog.OpenFiles
        acceptLabel: qsTr("Upload")
        nameFilters: [qsTr("Photos and videos (%1)").arg(controller.mediaPatterns), qsTr("All files (*)")]
        currentFolder: StandardPaths.standardLocations(StandardPaths.PicturesLocation)[0]
        onAccepted: controller.uploadUrls(selectedFiles, albumId)
    }

    FolderDialog {
        id: folderDialog
        property string albumId: ""
        title: qsTr("Upload a Folder")
        acceptLabel: qsTr("Upload")
        currentFolder: StandardPaths.standardLocations(StandardPaths.PicturesLocation)[0]
        onAccepted: controller.uploadUrls([selectedFolder], albumId)
    }

    TransfersPopup {
        id: transfers
        parent: Overlay.overlay
    }

    // capture: the Upload dialog (account, folder, album) for uploads from outside the app (SPEC-2026-11-27 §8.4).
    CaptureUploadDialog {
        id: uploadDialog
        parent: Overlay.overlay
    }
    // capture: free up space (SPEC-2026-11-27 §8.1.6).
    CaptureFreeUpDialog {
        id: freeUpDialog
        parent: Overlay.overlay
    }
    function showFreeUp() { freeUpDialog.open() }

    Connections {
        target: UploadRouter
        function onDialogRequested() { uploadDialog.openNext() }
    }
    Component.onCompleted: {
        Qt.callLater(uploadDialog.openNext) // requests from the command line at start
        // Automation: capture: upload dialog, folder browser, backup in the Library, free up space
        // (`capture <command> [argument]`); win-shell: the local viewer's Live/rotate/Show in Library
        // (`local state|live|rotate right|…`; SPEC-2026-11-27 §8.5).
        AutomationRegistry.register({
            "capture": argument => controller.captureAutomation(argument),
            "local": argument => localViewer.item ? localViewer.item.automation(argument) : "no local viewer"
        })
    }

    /// capture: the automation hook's `capture …` commands (screenshots, smoke tests).
    function captureAutomation(argument) {
        const name = argument.split(" ")[0]
        const rest = argument.substring(name.length + 1)
        switch (name) {
        case "dialog-folders": uploadDialog.openFolderPicker(); return "ok"
        case "dialog-folder": uploadDialog.folder = rest; return "ok"
        case "picker-open": uploadDialog.picker.openPath(rest); return "ok"
        case "picker-new": uploadDialog.picker.startNewFolder(rest); return "ok"
        case "picker-create": uploadDialog.picker.createNow(); return "ok"
        case "picker-choose": uploadDialog.picker.chooseCurrent(); return uploadDialog.folder
        case "source-option": { const p = rest.split(" "); Backup.setSourceOption(p[0], p[1], p[2] === "true"); return "ok" }
        case "freeup": freeUpDialog.open(); return "ok"
        case "freeup-plan": return JSON.stringify(Backup.freeUpPlan)
        case "freeup-recent": freeUpDialog.includeRecentChecked = rest !== "off"; return "ok"
        case "freeup-accept": freeUpDialog.accept(); return "ok"
        case "freeup-cancel": freeUpDialog.reject(); return "ok"
        case "local-count": return String(Backup.library.count) + " selected-local " +
                                   (AppWindow.activeGrid ? Backup.library.localCount(AppWindow.activeGrid.selectedFileIds()) : -1)
        case "local-paths": {
            const ids = AppWindow.activeGrid ? AppWindow.activeGrid.selectedFileIds() : []
            return ids.filter(id => id < 0).map(id => id + "=" + Backup.library.pathFor(id)).join(" ; ")
        }
        case "backup-selection": return String(Backup.backUpSelection(AppWindow.activeGrid ? AppWindow.activeGrid.selectedFileIds() : []))
        case "dialog-accept": uploadDialog.accept(); return "ok"
        case "dialog-cancel": uploadDialog.reject(); return "ok"
        }
        return "unknown capture command"
    }

    Connections {
        target: Uploads
        function onMessage(text) { Notifier.showMessage(text) }
        function onBatchFinished(done, failed) {
            if (failed > 0)
                Notifier.showMessage(qsTr("%n upload(s) failed.", "", failed), qsTr("Show"), () => controller.showTransfers(null))
            else
                Notifier.showMessage(qsTr("Uploaded %n item(s).", "", done))
        }
    }

    // MARK: Local viewer

    Loader {
        id: localViewer
        property string startPath: ""
        anchors.fill: parent
        active: false
        focus: active
        sourceComponent: LocalViewer {
            Component.onCompleted: model.path = localViewer.startPath
            onCloseRequested: localViewer.active = false
        }
    }
}
