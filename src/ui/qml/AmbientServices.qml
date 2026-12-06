// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// The window-wide parts of delight-a (SPEC-2026-11-27 §8.8, §8.9, Apple §16.8): the wallpaper shuffle and the photo colours follow the
/// account shown; the photo frame and Guest Mode windows; the "Add from Phone" dialog. One instance in the main window.
Item {
    id: services

    readonly property alias phoneDialog: phoneUploadDialog
    readonly property alias guestStartDialog: guestStart
    readonly property bool frameOpen: frameLoader.active
    readonly property var frameWindow: frameLoader.item
    readonly property var guestWindow: guestLoader.item
    /// Guest Mode's window is there: the main window hides until it is gone again.
    signal guestWindowOpened()
    signal guestWindowClosed()

    Binding { target: AmbientWallpaper; property: "session"; value: App.session }
    Binding { target: AmbientLook; property: "session"; value: App.session }

    Connections {
        target: AmbientWallpaper
        function onMessage(text) { Notifier.showMessage(text) }
    }

    /// Full screen slideshow (F5 / View › Photo Frame) of the page shown: an album, a memory, else the favourites.
    function openFrameForPage(page) {
        if (page && page.albumId && page.albumId.length > 0)
            openFrame("album", page.albumId, page.album && page.album.title ? page.album.title : page.title)
        else if (page && page.memoryId && page.memoryId.length > 0)
            openFrame("ids", page.fileIds, page.memoryTitle)
        else
            openFrame("favorites", "", qsTr("Favorites"))
    }
    function openFrame(source, key, title) {
        if (!App.session)
            return
        frameLoader.frameSource = source
        frameLoader.frameKey = key || ""
        frameLoader.frameTitle = title || ""
        frameLoader.active = true
    }
    function closeFrame() { frameLoader.active = false }

    Loader {
        id: frameLoader
        property string frameSource: "favorites"
        property string frameKey: ""
        property string frameTitle: ""
        active: false
        sourceComponent: FrameWindow {
            frameSource: frameLoader.frameSource
            frameKey: frameLoader.frameKey
            frameTitle: frameLoader.frameTitle
            onClosing: frameLoader.active = false
            onCloseRequested: frameLoader.active = false
        }
        onLoaded: {
            item.showFullScreen()
            item.raise()
            item.requestActivate()
        }
    }

    // Add from Phone (SPEC-2026-11-27 §8.9).
    function openPhoneUpload(albumId, title) {
        phoneUploadDialog.albumId = albumId || ""
        phoneUploadDialog.albumTitle = title || ""
        phoneUploadDialog.open()
    }
    PhoneUploadDialog {
        id: phoneUploadDialog
    }

    // Guest Mode (Apple §16.8 adapted): a full-screen window of its own; the main window and the others are hidden.
    function startGuestFor(page) {
        guestStart.prepare(page)
        guestStart.open()
    }
    GuestStartDialog {
        id: guestStart
        onStartRequested: (ids, titles) => GuestMode.start(ids, titles, App.session ? App.session.accountId : "")
    }
    Loader {
        id: guestLoader
        active: GuestMode.active && !!App.session
        sourceComponent: GuestWindow {}
        onLoaded: {
            services.guestWindowOpened()
            item.showFullScreen()
            item.raise()
            item.requestActivate()
        }
        onActiveChanged: if (!active) services.guestWindowClosed()
    }
}
