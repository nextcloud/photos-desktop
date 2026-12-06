// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtCore
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// Settings › Wallpaper (SPEC-2026-11-27 §8.8, Apple §16.8): the wallpaper and lock-screen shuffle, the photo frame, the Windows screen
/// saver's album, and the photo colours and living covers.
ColumnLayout {
    id: page
    spacing: Theme.spacingL

    AlbumModel { id: albums; session: App.session; kind: "all" }
    // linux-pass: albums are only synced once the Albums page was shown; the album choice was empty before.
    Component.onCompleted: if (App.session) App.session.refreshAlbums(false)
    PersonModel { id: people; session: App.session }
    MemoryModel { id: memories; session: App.session }

    readonly property var sources: [
        { key: "favorites", title: qsTr("Favorites") },
        { key: "photoOfDay", title: qsTr("Photo of the Day") },
        { key: "album", title: qsTr("An album") },
        { key: "person", title: qsTr("A person") },
        { key: "memory", title: qsTr("A memory") }
    ]

    Label {
        text: qsTr("Wallpaper")
        font: Theme.headingFont
    }

    CheckBox {
        text: qsTr("Change the wallpaper with my photos")
        enabled: AmbientWallpaper.canSetDesktop
        checked: AmbientWallpaper.enabled
        onToggled: AmbientWallpaper.enabled = checked
    }
    Label {
        textFormat: Text.PlainText
        Layout.fillWidth: true
        Layout.leftMargin: 28
        wrapMode: Text.Wrap
        color: Theme.secondaryText
        font: Theme.smallFont
        text: qsTr("The pictures are made from previews at the size of your screen and kept in the app's folder; archived photos are never used. The wallpaper changes while Nextcloud Photos runs, also in the background.")
              + " " + AmbientWallpaper.systemNote
    }

    GridLayout {
        Layout.leftMargin: 28
        columns: 2
        columnSpacing: Theme.spacingXl
        rowSpacing: Theme.spacingM
        enabled: AmbientWallpaper.enabled

        Label { text: qsTr("Photos") }
        RowLayout {
            spacing: Theme.spacingM
            ComboBox {
                id: sourceBox
                model: page.sources.map(s => s.title)
                currentIndex: Math.max(0, page.sources.findIndex(s => s.key === AmbientWallpaper.source))
                onActivated: index => {
                    const key = page.sources[index].key
                    if (key === "favorites" || key === "photoOfDay")
                        AmbientWallpaper.setSource(key, "", page.sources[index].title)
                    else
                        pickBox.pickFirst(key)
                }
            }
            ComboBox {
                id: pickBox
                visible: ["album", "person", "memory"].indexOf(page.sources[sourceBox.currentIndex].key) >= 0
                readonly property string kind: page.sources[sourceBox.currentIndex].key
                readonly property var entries: {
                    const result = []
                    const model = kind === "album" ? albums : kind === "person" ? people : memories
                    for (let i = 0; i < model.count; ++i) {
                        if (kind === "album") { const a = albums.get(i); result.push({ key: a.albumId, title: a.title }) }
                        else if (kind === "memory") { const m = memories.get(i); result.push({ key: m.memoryId, title: m.title }) }
                    }
                    if (kind === "person") {
                        for (let i = 0; i < personNames.count; ++i)
                            result.push({ key: personNames.itemAt(i).name, title: personNames.itemAt(i).name })
                    }
                    return result
                }
                function pickFirst(kind) {
                    Qt.callLater(() => {
                        if (entries.length > 0)
                            AmbientWallpaper.setSource(kind, entries[0].key, entries[0].title)
                    })
                }
                Layout.preferredWidth: 240
                model: entries.map(e => e.title)
                currentIndex: Math.max(0, entries.findIndex(e => e.key === AmbientWallpaper.sourceKey))
                onActivated: index => AmbientWallpaper.setSource(kind, entries[index].key, entries[index].title)
            }
            // People's names (the person model has no get()).
            Repeater {
                id: personNames
                model: people
                delegate: Item { required property string name; visible: false }
            }
        }

        //: Label before a choice of how often the wallpaper changes ("Change: every day")
        Label { text: qsTr("Change") }
        ComboBox {
            model: [qsTr("Every hour"), qsTr("Every day")]
            currentIndex: AmbientWallpaper.interval === "hourly" ? 0 : 1
            onActivated: index => AmbientWallpaper.interval = index === 0 ? "hourly" : "daily"
        }

        Label { text: qsTr("Show on") }
        ComboBox {
            enabled: AmbientWallpaper.canSetLockScreen
            //: Where the wallpaper is set: the desktop background (not the lock screen)
            model: [qsTr("Desktop"), qsTr("Lock screen"), qsTr("Desktop and lock screen")]
            currentIndex: AmbientWallpaper.targets - 1
            onActivated: index => AmbientWallpaper.targets = index + 1
        }

        Item { Layout.preferredWidth: 1; Layout.preferredHeight: 1 }
        CheckBox {
            text: qsTr("Shuffle")
            checked: AmbientWallpaper.shuffle
            onToggled: AmbientWallpaper.shuffle = checked
        }
    }

    RowLayout {
        Layout.leftMargin: 28
        spacing: Theme.spacingXl
        Rectangle {
            Layout.preferredWidth: 160
            Layout.preferredHeight: 90
            radius: Theme.radius
            color: Theme.placeholder
            clip: true
            Image {
                anchors.fill: parent
                source: AmbientWallpaper.currentFile.length > 0 ? App.fileUrl(AmbientWallpaper.currentFile) : ""
                fillMode: Image.PreserveAspectCrop
                asynchronous: true
                sourceSize: Qt.size(320, 180)
                cache: false
            }
        }
        ColumnLayout {
            spacing: Theme.spacingS
            Label {
                textFormat: Text.PlainText
                text: AmbientWallpaper.statusText
                color: Theme.secondaryText
                visible: text.length > 0
            }
            Button {
                text: qsTr("Next Picture")
                enabled: AmbientWallpaper.enabled && !AmbientWallpaper.busy
                onClicked: AmbientWallpaper.nextPicture()
            }
        }
    }

    Label {
        Layout.topMargin: Theme.spacingXl
        text: qsTr("Photo Frame")
        font: Theme.sectionFont
    }
    Label {
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        color: Theme.secondaryText
        font: Theme.smallFont
        text: qsTr("View › Photo Frame (F5) shows the album or memory on screen as a full-screen slideshow, also offline, and keeps the display on.")
    }
    Settings {
        id: frameSettings
        category: "frame"
        property int seconds: 10
        property bool showClock: true
        property bool shuffle: true
    }
    RowLayout {
        spacing: Theme.spacingXl
        Label { text: qsTr("Each photo for") }
        SpinBox {
            from: 3
            to: 600
            value: frameSettings.seconds
            onValueModified: frameSettings.seconds = value
        }
        Label { text: qsTr("seconds") }
    }
    CheckBox {
        text: qsTr("Show the clock")
        checked: frameSettings.showClock
        onToggled: frameSettings.showClock = checked
    }
    CheckBox {
        text: qsTr("Shuffle")
        checked: frameSettings.shuffle
        onToggled: frameSettings.shuffle = checked
    }

    // The Windows screen saver (SPEC-2026-11-27 §8.8): NextcloudPhotos.scr reads the album's cached previews.
    Label {
        Layout.topMargin: Theme.spacingXl
        visible: Theme.isWindows
        text: qsTr("Screen Saver")
        font: Theme.sectionFont
    }
    RowLayout {
        visible: Theme.isWindows
        spacing: Theme.spacingXl
        Label { text: qsTr("Album") }
        ComboBox {
            id: saverBox
            Layout.preferredWidth: 260
            readonly property var entries: {
                //: First entry of the album list: no album chosen
                const result = [{ key: "", title: qsTr("None") }]
                for (let i = 0; i < albums.count; ++i) { const a = albums.get(i); result.push({ key: a.albumId, title: a.title }) }
                return result
            }
            property string chosen: AmbientWallpaper.screensaverAlbumId()
            model: entries.map(e => e.title)
            currentIndex: Math.max(0, entries.findIndex(e => e.key === chosen))
            onActivated: index => {
                AmbientWallpaper.setScreensaverAlbum(entries[index].key, entries[index].title)
                chosen = entries[index].key
            }
        }
        // win-verify: Windows lists only the screen savers in its own folder; this makes ours the current one.
        Button {
            text: qsTr("Use as Screen Saver…")
            onClicked: AmbientWallpaper.openScreensaverSettings()
        }
    }
    Label {
        visible: Theme.isWindows
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        color: Theme.secondaryText
        font: Theme.smallFont
        text: qsTr("“Use as Screen Saver…” makes “Nextcloud Photos” your screen saver and opens Windows' screen saver settings. It shows the previews of this album kept on this computer, never downloads anything and shows nothing while the app lock is on.")
    }

    Label {
        Layout.topMargin: Theme.spacingXl
        //: Section heading, noun: how the app looks (appearance)
        text: qsTr("Look")
        font: Theme.sectionFont
    }
    RowLayout {
        spacing: Theme.spacingXl
        Label { text: qsTr("Viewer background") }
        ComboBox {
            //: The viewer's background: tinted with the colour of the photo
            model: [qsTr("Photo colour"), qsTr("Black")]
            currentIndex: AmbientLook.viewerBackground === "black" ? 1 : 0
            onActivated: index => AmbientLook.viewerBackground = index === 1 ? "black" : "photo"
        }
    }
    CheckBox {
        text: qsTr("Tint album headers with photo colours")
        checked: AmbientLook.tintHeaders
        onToggled: AmbientLook.tintHeaders = checked
    }
    CheckBox {
        text: qsTr("Living album covers")
        checked: AmbientLook.livingCovers
        enabled: !AmbientLook.reduceMotion
        onToggled: AmbientLook.livingCovers = checked
    }
    Label {
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        color: Theme.secondaryText
        font: Theme.smallFont
        text: AmbientLook.reduceMotion ? qsTr("Your system asks for less motion: covers stay still and photos change without fading.")
              : AmbientLook.increaseContrast ? qsTr("Your system asks for more contrast: no photo colours are used.")
              : qsTr("Album covers slowly change between a few of the album's best photos.")
    }
}
