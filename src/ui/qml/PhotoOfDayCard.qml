// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// The photo of the day (SPEC-2026-11-27 §7.1 row §15.8.4) as a card at the top of Memories: opens the photo; its menu sets it
/// as the wallpaper or makes the photo of the day the wallpaper every day (SPEC-2026-11-27 §8.8).
ColumnLayout {
    id: root

    property real cardWidth: 340
    readonly property alias model: photo
    spacing: Theme.spacingM
    visible: photo.available

    PhotoOfDayModel {
        id: photo
        session: App.session
    }
    MediaModel {
        id: single
        session: App.session
        source: "ids"
        key: photo.fileId > 0 ? String(photo.fileId) : ""
    }

    Label {
        text: qsTr("Photo of the Day")
        font: Theme.sectionFont
    }
    MemoryCard {
        id: card
        Layout.preferredWidth: root.cardWidth
        Layout.preferredHeight: Math.round(root.cardWidth * 0.56)
        cardTitle: photo.caption
        cardSubtitle: photo.dateText
        coverFileId: photo.fileId
        coverEtagValue: photo.etag
        onOpened: if (single.count > 0) Navigator.openViewer(single, 0)
        TapHandler {
            acceptedButtons: Qt.RightButton
            onTapped: menu.popup()
        }
        Keys.onMenuPressed: menu.popup(card, 0, card.height)
        Menu {
            id: menu
            MenuItem {
                text: qsTr("Use as Wallpaper")
                enabled: AmbientWallpaper.canSetDesktop
                onTriggered: AmbientWallpaper.useNow(photo.fileId)
            }
            MenuItem {
                text: qsTr("Show the Photo of the Day as Wallpaper Every Day")
                enabled: AmbientWallpaper.canSetDesktop
                checkable: true
                checked: AmbientWallpaper.enabled && AmbientWallpaper.source === "photoOfDay"
                onTriggered: {
                    AmbientWallpaper.setSource("photoOfDay", "", qsTr("Photo of the Day"))
                    AmbientWallpaper.interval = "daily"
                    AmbientWallpaper.enabled = true
                }
            }
        }
    }
}
