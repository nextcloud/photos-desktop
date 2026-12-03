// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// The window-wide parts of Discover (SPEC-2026-11-27 §5.5, §8.6, SPEC §8, Apple §16.2): the command palette, the lock screen, native
/// notifications of the account, and the Linux desktop search providers. One instance in the main window.
Item {
    id: services

    readonly property alias commandPalette: palette
    readonly property alias notifications: notifications
    readonly property alias desktopSearch: desktopSearch

    function bringToFront() {
        window.show()
        window.raise()
        window.requestActivate()
    }

    CommandPalette {
        id: palette
    }

    LockScreen {}

    NotificationCenter {
        id: notifications
        session: App.session
        onActivated: (objectType, objectId) => {
            services.bringToFront()
            if (objectType === "onthisday")
                window.navigate("memories")
            else if (objectType.indexOf("album") >= 0)
                window.navigate("albums")
        }
    }

    DesktopSearchProvider {
        id: desktopSearch
        session: App.session
        onActivated: (kind, key, query) => {
            services.bringToFront()
            if (AppLock.locked)
                return
            if (kind === "album")
                window.navigate("album", { albumId: key })
            else if (kind === "place")
                window.navigate("place", { name: key })
            else if (kind === "smartAlbum")
                window.navigate("smartAlbum", { smartAlbumId: key })
            else
                window.navigate("search", { text: query.length > 0 ? query : key })
        }
    }
}
