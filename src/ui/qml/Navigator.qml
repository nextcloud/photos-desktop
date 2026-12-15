// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma Singleton
import QtQuick
import Nextcloud.Photos

/// Going somewhere in the main window, from any QML file: a page (`Navigator.navigate("album", { albumId: id })`), the
/// viewer, the editor, a film, Settings, and the window's own dialogs. The pages are MainView's; what lies over them
/// is in Overlays.qml.
QtObject {
    /// The main window's content.
    readonly property Overlays host: AppWindow.overlays

    /// A page by its route (MainView.routes) and the route's arguments.
    function navigate(destination, params) {
        if (AppWindow.mainView)
            AppWindow.mainView.navigate(destination, params || {})
    }
    /// One of the pages that are opened on top of the current one (Back returns), closing the viewer first.
    function openDelightPage(file, args) { return host.openDelightPage(file, args) }

    function openViewer(model, index) { host.openViewer(model, index) }
    function closeViewer() { host.closeViewer() }
    function openEditor(fileId) { host.openEditor(fileId) }
    function playFilm(memory) { host.playFilm(memory) }
    function playThroughTheYears(person) { host.playThroughTheYears(person) }

    function openSettings() { host.openSettings() }
    /// Settings at a page by name ("backup", "storage", "about", …).
    function openSettingsPage(name) { host.openSettingsPage(name) }
    function openCommandPalette(text) { host.openCommandPalette(text) }
    function openPublicLink(text) { host.openPublicLink(text) }
    /// A place of the app by a parsed link ({ kind: "photo", fileId: … }; LinkHandler.qml).
    function openRoute(route) { host.linkHandler.openRoute(route) }
    /// The photo frame of the page in front; Add from Phone; Guest Mode's start dialog.
    function openPhotoFrame() { host.openPhotoFrame() }
    function addFromPhone(albumId, title) { host.addFromPhone(albumId, title) }
    function startGuestMode() { host.startGuestMode() }

    // The window's dialogs.
    /// New Album…; with `fileIds`, the photos that go into it.
    function newAlbum(fileIds) { host.newAlbum(fileIds) }
    function exportSelection() { host.exportSelection() }
    function confirmDelete(fileIds) { host.confirmDelete(fileIds) }
    function openTags(fileIds) { host.openTags(fileIds) }
    function adjustDate(fileIds) { host.adjustDate(fileIds) }
    function adjustLocation(fileIds) { host.adjustLocation(fileIds) }
    function applyPreset(fileIds) { host.applyPreset(fileIds) }
    function showAbout() { host.showAbout() }

    /// The main window in front (a notification was clicked, a reminder fired).
    function bringToFront() {
        const main = AppWindow.window
        if (!main)
            return
        main.show()
        main.raise()
        main.requestActivate()
    }
}
