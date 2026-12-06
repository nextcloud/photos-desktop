// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import Nextcloud.Photos

/// A living album cover (SPEC-2026-11-27 §7.1 row §16.8; Apple §16.8.2 adapted): the cover, then every few seconds a slow
/// cross-fade to another of the album's key photos (favourites first) and back. Still with Reduce Motion, with
/// Settings › Wallpaper & Look › "Living album covers" off, or while the card is not on screen.
Item {
    id: cover

    property var coverFileId: 0
    property string coverEtag
    property string albumId
    /// The card is on screen (the grid's delegates outside the viewport are kept, but should not animate).
    property bool live: true
    readonly property var photos: AmbientLook.coverRevision >= 0 && albumId.length > 0 ? AmbientLook.livingCover(albumId) : []
    property int step: 0
    readonly property bool moving: live && photos.length > 1 && !AmbientLook.reduceMotion && AmbientLook.livingCovers
                                   && Window.window && Window.window.visible

    Image {
        id: still
        anchors.fill: parent
        visible: cover.coverFileId > 0
        source: cover.coverFileId > 0 ? "image://photos/" + cover.coverFileId + "/256?etag=" + encodeURIComponent(cover.coverEtag) : ""
        fillMode: Image.PreserveAspectCrop
        asynchronous: true
        sourceSize: Qt.size(256, 256)
        opacity: status === Image.Ready ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: Motion.fade } }
    }
    Image {
        id: living
        anchors.fill: parent
        fillMode: Image.PreserveAspectCrop
        asynchronous: true
        sourceSize: Qt.size(256, 256)
        opacity: cover.moving && cover.step % 2 === 1 && status === Image.Ready ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: Motion.fading(1600); easing.type: Easing.InOutSine } }
    }
    Timer {
        // A slightly different pace per album, so the grid does not change in lockstep.
        interval: 6000 + (cover.albumId.length * 397) % 3000
        repeat: true
        running: cover.moving
        onTriggered: {
            cover.step = (cover.step + 1) % (cover.photos.length * 2)
            // Even steps show the cover, odd steps the next key photo (skipping the cover itself, which is first).
            if (cover.step % 2 === 1) {
                const index = 1 + ((cover.step - 1) / 2) % (cover.photos.length - 1)
                living.source = cover.photos[index].source
            }
        }
    }
}
