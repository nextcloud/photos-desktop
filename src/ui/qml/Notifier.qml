// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma Singleton
import QtQuick
import Nextcloud.Photos

/// Short messages at the bottom of a window (MessageBanner). A message goes to the window it is about: the one given
/// with showMessageIn(), else the active window when it has a banner of its own (Settings, Import), else the main
/// window.
QtObject {
    id: notifier

    /// The main window's banner (Main.qml).
    property MessageBanner mainBanner
    /// The banners of other windows, while those are open (a MessageBanner with `registered: true` adds itself).
    property list<MessageBanner> otherBanners

    function add(banner) {
        if (otherBanners.indexOf(banner) < 0)
            otherBanners.push(banner)
    }
    function remove(banner) {
        const at = otherBanners.indexOf(banner)
        if (at >= 0)
            otherBanners.splice(at, 1)
    }

    function bannerOf(hostWindow) {
        if (!hostWindow)
            return null
        if (mainBanner && mainBanner.hostWindow === hostWindow)
            return mainBanner
        for (let i = 0; i < otherBanners.length; ++i) {
            if (otherBanners[i].hostWindow === hostWindow)
                return otherBanners[i]
        }
        return null
    }

    /// `actionText` and `handler` add a button to the message ("Undo", "Show").
    function showMessage(text, actionText, handler) {
        let target = null
        for (let i = 0; i < otherBanners.length && !target; ++i) {
            if (otherBanners[i].hostWindow && otherBanners[i].hostWindow.active)
                target = otherBanners[i]
        }
        target = target || mainBanner
        if (target)
            target.show(text, actionText, handler)
    }

    /// The message in the window of `item` (for parts that live in more than one kind of window).
    function showMessageIn(item, text, actionText, handler) {
        const target = bannerOf(item ? item.Window.window : null)
        if (target)
            target.show(text, actionText, handler)
        else
            showMessage(text, actionText, handler)
    }
}
