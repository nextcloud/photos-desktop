// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// Everything inside the main window (Main.qml): the pages (MainView, or the sign-in page), and what lies over them —
/// the viewer, the editor, a film, the window-wide services (uploads, culling, organising, Discover, the ambient
/// features, links), the message banner and the window's own dialogs; Settings and Import are windows of their own
/// that are opened from here. Other QML files do not use this directly: they go through Navigator (open something),
/// AppWindow (what is open, the services) and Notifier (messages).
Item {
    id: overlays

    /// The page area with the sidebar, while an account is shown.
    readonly property MainView mainView: contentLoader.item as MainView
    readonly property alias uploadController: uploadController
    readonly property alias cull: cullServices
    readonly property alias organize: organizeServices
    readonly property alias banner: banner
    readonly property alias linkHandler: linkHandler
    readonly property alias ambient: ambient

    readonly property bool viewerActive: viewer.active
    /// The open viewer (Viewer.qml), editor (Editor.qml) and film (FilmPlayer.qml), or null.
    readonly property var viewerItem: viewer.item
    readonly property bool editorActive: editorLoader.active
    readonly property var editorFileId: editorLoader.fileId
    readonly property var editorItem: editorLoader.item
    readonly property bool filmActive: filmLoader.active

    /// The parts the automation commands reach (Automation.qml; ids are not visible outside this file).
    readonly property QtObject automationParts: QtObject {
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
        onOpenRequested: { Navigator.bringToFront(); Navigator.navigate("prompts") }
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
            const grid = AppWindow.activeGrid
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
            infoVisible: AppWindow.infoVisible
            onCloseRequested: {
                const fileId = currentFileId
                viewer.active = false
                if (AppWindow.activeGrid && viewer.model) {
                    const index = viewer.model.indexOf(fileId)
                    if (index >= 0) {
                        AppWindow.activeGrid.selectIndex(index)
                        AppWindow.activeGrid.ensureVisible(index)
                        Qt.callLater(viewerZoom.zoom, false, viewer.model, index) // d8-quality: back into its tile
                    }
                    AppWindow.activeGrid.forceActiveFocus()
                }
            }
            onInfoToggled: AppWindow.infoVisible = !AppWindow.infoVisible
        }
    }

    // edit2: Apply Preset… on the selection.
    function applyPreset(fileIds) { editBatchDialog.openFor(fileIds) }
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
                else if (AppWindow.activeGrid)
                    AppWindow.activeGrid.forceActiveFocus()
            }
        }
    }

    Loader {
        id: settingsWindow
        active: false
        sourceComponent: SettingsWindow {
            transientParent: AppWindow.window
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
    function openCommandPalette(text) { discover.commandPalette.openWith(text) }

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
        onGuestWindowOpened: overlays.hideForGuest()
        onGuestWindowClosed: overlays.showAfterGuest()
    }
    /// The photo frame of the page in front; Add from Phone; Guest Mode's start dialog.
    function openPhotoFrame() { ambient.openFrameForPage(mainView ? mainView.stack.currentItem : null) }
    function addFromPhone(albumId, title) { ambient.openPhoneUpload(albumId, title) }
    function startGuestMode() { ambient.startGuestFor(mainView ? mainView.stack.currentItem : null) }
    function hideForGuest() {
        settingsWindow.active = false
        importWindow.active = false
        closeViewer()
        AppWindow.window.hide()
    }
    function showAfterGuest() { Navigator.bringToFront() }
    function showGuestWindow() {
        if (ambient.guestWindow) {
            ambient.guestWindow.showFullScreen()
            ambient.guestWindow.raise()
            ambient.guestWindow.requestActivate()
        }
    }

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
        onDetailsRequested: overlays.openSettingsPage("about")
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

    /// New Album…; with `fileIds`, the photos that go into the new album.
    function newAlbum(fileIds) {
        if (fileIds !== undefined)
            newAlbumDialog.pendingFileIds = fileIds
        newAlbumDialog.open()
    }
    NewAlbumDialog {
        id: newAlbumDialog
        anchors.centerIn: parent
        onAccepted: {
            const id = App.session.createAlbum(albumName)
            if (pendingFileIds.length > 0)
                App.session.addToAlbum(id, pendingFileIds)
            Navigator.navigate("album", { albumId: id, title: albumName })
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
                Navigator.bringToFront()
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
            else if (AppWindow.activeGrid)
                AppWindow.activeGrid.clearSelection()
        }
    }

    function exportSelection() { exportDialog.open() }
    FolderDialog {
        id: exportDialog
        title: qsTr("Export to Folder")
        onAccepted: {
            const ids = viewer.active ? [viewer.item.currentFileId] : AppWindow.activeGrid.selectedFileIds()
            App.session.exportItems(ids, selectedFolder.toString())
            banner.show(qsTr("Exporting %n item(s)…", "", ids.length))
        }
    }

    AboutDialog {
        id: aboutDialog
        anchors.centerIn: parent
    }
    function showAbout() { aboutDialog.open() }

    // share-offline: links from outside (SPEC §4.8).
    LinkHandler {
        id: linkHandler
        anchors.fill: parent
    }
    function openPublicLink(text) { linkHandler.openPublicLink(text) }
    // Login links ask before they sign in (SPEC §5.1).
    LoginLinkDialog {
        parent: Overlay.overlay
        anchors.centerIn: parent
    }
    // core-finish: Adjust Date & Time… / Adjust Location…
    MetadataDialogs { id: metadataDialogs }
    // organize: Import Library…, smart album builder, batch fixes, GPX, folder rules (Apple §15.7, §16.4).
    OrganizeServices { id: organizeServices; anchors.fill: parent }
    function adjustDate(fileIds) { metadataDialogs.openDate(fileIds) }
    function adjustLocation(fileIds) { metadataDialogs.openLocation(fileIds) }
}
