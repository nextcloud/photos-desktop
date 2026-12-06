// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtCore
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// Settings in pages (Apple §20.4.2): Account, Library, Storage, Server features, About. A window of its own, as the
/// Settings of Windows and Mac apps and GNOME's preferences window are.
ApplicationWindow {
    id: settings
    // Right-to-left languages: the whole window mirrors (SPEC §9.2); Icon mirrors the arrows that say a direction.
    LayoutMirroring.enabled: Application.layoutDirection === Qt.RightToLeft
    LayoutMirroring.childrenInherit: true
    width: 760
    height: 600 // linux-pass: all pages fit below GNOME's header bar
    minimumWidth: 600
    minimumHeight: 420
    title: Theme.isGnome ? qsTr("Preferences") : qsTr("Settings")
    color: settingsChrome.radius > 0 ? "transparent" : Theme.contentBackground
    flags: Csd.enabled ? (Qt.Dialog | Qt.FramelessWindowHint) : Qt.Dialog

    // linux-polish: GNOME's preferences window has a header bar with the title and the window buttons.
    header: PageHeader {
        cornerRadius: settingsChrome.radius // linux-polish
        visible: Csd.enabled
        title: settings.title
    }
    CsdWindowChrome { id: settingsChrome }

    property string page: "account"
    // Pages merged into others (fewer, fuller pages); the old keys still open the page that holds them now.
    readonly property var movedPages: ({ uploads: "backup", map: "privacy", fileManager: "advanced", organize: "library" })
    onPageChanged: if (movedPages[page]) page = movedPages[page]

    RowLayout {
        anchors.fill: parent
        spacing: 0

        Rectangle {
            Layout.fillHeight: true
            Layout.preferredWidth: 200
            color: Theme.sidebarBackground
            // linux-pass: the page list scrolls when the window is shorter than the list (13 pages under GNOME's
            // header bar did not fit; 9 since the merge, still scrolls on small screens).
            Flickable {
                anchors.fill: parent
                contentHeight: pageList.implicitHeight + 24
                boundsBehavior: Flickable.StopAtBounds
                clip: true
                ScrollBar.vertical: ScrollBar {}
            ColumnLayout {
                id: pageList
                y: 12
                width: parent.width
                spacing: 1
                Repeater {
                    // Pages by key, so features can add pages without renumbering (Map, File Manager, Backup…).
                    model: [
                        { key: "account", title: qsTr("Account"), icon: "account" },
                        { key: "library", title: qsTr("Library"), icon: "library" },
                        { key: "storage", title: qsTr("Storage"), icon: "download" },
                        { key: "server", title: qsTr("Server"), icon: "info" },
                        // Discover: app lock (SPEC §8)
                        { key: "privacy", title: qsTr("Privacy"), icon: "lock" },
                        // D3, capture: Backup and the Upload dialog (SPEC §7.17, SPEC-2026-11-27 §8.4) with their bandwidth limits
                        { key: "backup", title: qsTr("Backup & Uploads"), icon: "upload" },
                        // delight-a: wallpaper, photo frame, screen saver, photo colours
                        { key: "wallpaper", title: qsTr("Wallpaper & Look"), icon: "photo" },
                        // core-finish; the file manager's upload actions (feat/qt-upload) are part of it
                        { key: "advanced", title: qsTr("Advanced"), icon: "settings" },
                        // packaging: version and updates
                        { key: "about", title: qsTr("About"), icon: "info" }
                        // Map is part of Privacy, folder rules (organize) part of Library: see movedPages.
                    ]
                    delegate: SidebarRow {
                        required property var modelData
                        required property int index
                        text: modelData.title
                        iconId: modelData.icon
                        selected: settings.page === modelData.key
                        onClicked: settings.page = modelData.key
                    }
                }
            }
            }
        }
        Rectangle { Layout.fillHeight: true; implicitWidth: 1; color: Theme.separator }

        ScrollView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentWidth: availableWidth

            ColumnLayout {
                width: parent.width
                spacing: Theme.spacingXxl

                Item { implicitHeight: 8 }

                // Account
                SettingsGroup {
                    visible: settings.page === "account"
                    title: qsTr("Account")
                    SettingsRow { label: qsTr("Name"); value: App.session ? App.session.displayName : "" }
                    SettingsRow { label: qsTr("User"); value: App.session ? App.session.userId : "" }
                    SettingsRow { label: qsTr("Server"); value: App.session ? App.session.serverUrl : "" }
                    RowLayout {
                        spacing: Theme.spacingM
                        Button {
                            text: qsTr("Open in Browser")
                            onClicked: App.openUrl(App.session.serverUrl + "/index.php/apps/photos/")
                        }
                        Button {
                            text: qsTr("Remove Account…")
                            onClicked: {
                                settings.close()
                                App.removeAccount(App.session.accountId)
                            }
                        }
                    }
                }

                // Library
                SettingsGroup {
                    visible: settings.page === "library"
                    title: qsTr("Library")
                    SettingsRow {
                        label: qsTr("Timeline folders")
                        value: App.session ? (App.session.features.sourceFolders || []).join(", ") : ""
                    }
                    SettingsRow {
                        label: qsTr("Upload folder")
                        value: App.session ? App.session.features.uploadFolder || "" : ""
                    }
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        color: Theme.secondaryText
                        font: Theme.smallFont
                        text: qsTr("These are the settings of the Photos app on your server; you can change them there.")
                    }
                    CheckBox {
                        text: qsTr("Square tiles")
                        checked: Commands.all.squareTiles.checked
                        onToggled: Commands.all.squareTiles.trigger()
                    }
                    // Discover: the memories strip at the top of the Library.
                    CheckBox {
                        text: qsTr("Show memories in the Library")
                        checked: discoverSettings.showMemories
                        onToggled: discoverSettings.showMemories = checked
                        Settings {
                            id: discoverSettings
                            category: "library"
                            property bool showMemories: true
                        }
                    }
                    Button {
                        text: qsTr("Sync Now")
                        onClicked: App.session.syncNow()
                    }
                }

                // Storage
                SettingsGroup {
                    visible: settings.page === "storage"
                    title: qsTr("Storage")
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        text: qsTr("Previews and recently viewed originals are kept on this computer so the library opens fast and works offline. They are removed automatically when the space is used up.")
                    }
                    // d8-quality: the preview cache's limit and use (SPEC §5.5, Apple §18.2.3).
                    CacheSettingsSection {}
                    Button {
                        text: qsTr("Clear Cache")
                        onClicked: clearDialog.open()
                    }
                    // share-offline: offline files and desktop-client copies (SPEC §7.19, §5.6).
                    OfflineSettings {}
                    // memory-perf: smart offline (SPEC §7.19, Apple §15.8.1).
                    SmartOfflineSettings {}
                }

                // Server features
                SettingsGroup {
                    visible: settings.page === "server"
                    title: qsTr("Server")
                    SettingsRow { label: qsTr("Nextcloud"); value: App.session ? App.session.features.serverVersion || "" : "" }
                    SettingsRow { label: qsTr("Photos app"); value: App.session ? App.session.features.photosAppVersion || qsTr("Unknown") : "" }
                    Label {
                        Layout.topMargin: Theme.spacingM
                        text: qsTr("Features")
                        font: Theme.sectionFont
                    }
                    Repeater {
                        model: [
                            ["photosDAV", qsTr("Albums")], ["places", qsTr("Places")], ["recognize", qsTr("People (Recognize)")],
                            ["systemtags", qsTr("Tags")], ["trashbin", qsTr("Trash bin")], ["notifications", qsTr("Notifications")],
                            ["publicLinks", qsTr("Public links")], ["metadataEdit", qsTr("Editing date and location")],
                            ["notifyPush", qsTr("Instant updates (notify_push)")], ["albumCover", qsTr("Album covers")],
                            ["placeCountry", qsTr("Countries of places")], ["captions", qsTr("Photo descriptions")],
                            ["videoRenditions", qsTr("Video conversion")], ["taskOCR", qsTr("Text recognition (Assistant)")],
                            ["configAPI", qsTr("Photos settings API")], ["contentHash", qsTr("Content hashes")]
                        ]
                        delegate: RowLayout {
                            id: rowDelegate
                            required property var modelData
                            Layout.fillWidth: true
                            Label { textFormat: Text.PlainText; text: rowDelegate.modelData[1]; Layout.fillWidth: true }
                            Label {
                                readonly property bool on: App.session && App.session.features[rowDelegate.modelData[0]] === true
                                text: on ? qsTr("Available") : qsTr("Not available")
                                color: on ? Theme.success : Theme.tertiaryText
                            }
                        }
                    }
                    Button {
                        Layout.topMargin: Theme.spacingM
                        text: qsTr("Check Again")
                        onClicked: App.session.detectFeatures()
                    }
                }

                // Backup (D3)
                BackupSettingsPage {
                    visible: settings.page === "backup"
                    Layout.fillWidth: true
                    Layout.leftMargin: Theme.margin
                    Layout.rightMargin: Theme.margin
                }

                // capture: Uploads (SPEC-2026-11-27 §8.4)
                CaptureUploadSettings {
                    visible: settings.page === "backup" // Backup & Uploads
                    Layout.fillWidth: true
                    Layout.leftMargin: Theme.margin
                    Layout.rightMargin: Theme.margin
                }

                // media-finish: bandwidth limits (SPEC §7.17.2) under Backup and Uploads.
                TransferLimitsSettings {
                    visible: settings.page === "backup"
                    Layout.fillWidth: true
                    Layout.leftMargin: Theme.margin
                    Layout.rightMargin: Theme.margin
                }

                // Discover: Privacy (SPEC §8).
                PrivacySettings {
                    visible: settings.page === "privacy"
                    Layout.fillWidth: true
                    Layout.leftMargin: Theme.margin
                    Layout.rightMargin: Theme.margin
                }

                // Map (discover, SPEC §7.8): the tile server.
                SettingsGroup {
                    visible: settings.page === "privacy" // the tile server is a privacy choice
                    //: Section heading, noun: settings of the map in Places
                    title: qsTr("Map")
                    section: true
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        text: qsTr("The map in Places shows map tiles from this server. Use {z}, {x} and {y} for the zoom level and the tile.")
                    }
                    TextField {
                        id: tileField
                        Layout.fillWidth: true
                        text: MapSettings.tileUrl
                        placeholderText: MapSettings.defaultTileUrl
                        Accessible.name: qsTr("Address of the map tiles")
                        selectByMouse: true
                        readOnly: MapSettings.tileUrlManaged // server-verify: policy map_tile_url
                        onAccepted: if (MapSettings.isValidTileUrl(text)) MapSettings.tileUrl = text
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: tileField.text.length > 0 && !MapSettings.isValidTileUrl(tileField.text)
                        text: qsTr("Enter an http or https address with {z}, {x} and {y}.")
                        color: Theme.danger
                        font: Theme.smallFont
                    }
                    Label { // server-verify: policy map_tile_url
                        Layout.fillWidth: true
                        visible: MapSettings.tileUrlManaged
                        wrapMode: Text.Wrap
                        font: Theme.smallFont
                        text: qsTr("Your organisation has set the map's tile server.")
                    }
                    RowLayout {
                        visible: !MapSettings.tileUrlManaged
                        spacing: Theme.spacingM
                        Button {
                            //: Button: uses the address typed for the map tiles
                            text: qsTr("Apply")
                            enabled: MapSettings.isValidTileUrl(tileField.text) && tileField.text !== MapSettings.tileUrl
                            onClicked: MapSettings.tileUrl = tileField.text
                        }
                        Button {
                            text: qsTr("Use OpenStreetMap")
                            enabled: MapSettings.tileUrl !== MapSettings.defaultTileUrl
                            onClicked: {
                                MapSettings.tileUrl = MapSettings.defaultTileUrl
                                tileField.text = MapSettings.defaultTileUrl
                            }
                        }
                    }
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        color: Theme.secondaryText
                        font: Theme.smallFont
                        text: MapSettings.usesOpenStreetMap
                              ? qsTr("OpenStreetMap's tiles are free for light use. Tiles are kept on this computer for 30 days and never downloaded in advance.")
                              : qsTr("Tiles are kept on this computer for 30 days and never downloaded in advance.")
                    }
                }

                // delight-a: Settings › Wallpaper & Look (SPEC-2026-11-27 §8.8, Apple §16.8)
                AmbientSettingsPage {
                    visible: settings.page === "wallpaper"
                    Layout.fillWidth: true
                    Layout.leftMargin: Theme.margin
                    Layout.rightMargin: Theme.margin
                }

                // organize: folder rules (Apple §16.4.4)
                FolderRulesSettings {
                    visible: settings.page === "library" // folder rules sort what reaches the library
                    Layout.fillWidth: true
                    Layout.leftMargin: Theme.margin
                    Layout.rightMargin: Theme.margin
                }

                // core-finish: diagnostics log and export, managed policies
                AdvancedSettingsPage {
                    visible: settings.page === "advanced"
                }

                // File manager (Linux; SPEC-2026-11-27 §8.4; feat/qt-upload): the upload actions for GNOME Files and Dolphin.
                SettingsGroup {
                    visible: settings.page === "advanced" && ShellIntegration.available
                    title: qsTr("File Manager")
                    section: true
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        text: qsTr("Add “Upload to Nextcloud Photos” to your file manager, for the photos and folders you select. Every file manager also offers “Open with Nextcloud Photos” for photos and videos.")
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.spacingXl
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Label { text: qsTr("GNOME Files") }
                            Label {
                                Layout.fillWidth: true
                                wrapMode: Text.Wrap
                                color: Theme.secondaryText
                                font: Theme.smallFont
                                text: ShellIntegration.nautilusInstalled ? qsTr("Installed: right-click › Scripts › Upload to Nextcloud Photos")
                                                                         : qsTr("A script in Scripts of the context menu")
                            }
                        }
                        Button {
                            text: ShellIntegration.nautilusInstalled ? qsTr("Remove") : qsTr("Install")
                            onClicked: ShellIntegration.nautilusInstalled ? ShellIntegration.removeNautilusScript()
                                                                          : ShellIntegration.installNautilusScript()
                        }
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.spacingXl
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Label { text: qsTr("Dolphin") }
                            Label {
                                Layout.fillWidth: true
                                wrapMode: Text.Wrap
                                color: Theme.secondaryText
                                font: Theme.smallFont
                                text: ShellIntegration.dolphinInstalled ? qsTr("Installed: right-click › Nextcloud Photos › Upload to Nextcloud Photos")
                                                                        : qsTr("An action in the context menu")
                            }
                        }
                        Button {
                            text: ShellIntegration.dolphinInstalled ? qsTr("Remove") : qsTr("Install")
                            onClicked: ShellIntegration.dolphinInstalled ? ShellIntegration.removeDolphinServiceMenu()
                                                                         : ShellIntegration.installDolphinServiceMenu()
                        }
                    }
                }

                // packaging: About, with the update check (SPEC §2).
                UpdatesAboutPage {
                    visible: settings.page === "about"
                    Layout.fillWidth: true
                    Layout.leftMargin: Theme.margin
                    Layout.rightMargin: Theme.margin
                }

                Item { implicitHeight: 16 }
            }
        }
    }

    // Messages about this window show in it (Notifier.qml).
    MessageBanner {
        id: windowBanner
        z: 20
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 24
        Component.onCompleted: Notifier.add(windowBanner)
        Component.onDestruction: Notifier.remove(windowBanner)
    }

    // Discover: the lock screen covers this window too (SPEC §8).
    LockScreen {}

    Dialog {
        id: clearDialog
        anchors.centerIn: parent
        modal: true
        title: qsTr("Clear the cache?")
        standardButtons: Dialog.Cancel | Dialog.Ok
        Label { text: qsTr("Previews are loaded again from your server when needed."); width: 340; wrapMode: Text.Wrap }
        onAccepted: App.session.clearCache()
    }

    component SettingsGroup: ColumnLayout {
        property string title
        /// A group shown under another page's title (Map in Privacy, File Manager in Advanced): a section heading.
        property bool section: false
        Layout.fillWidth: true
        Layout.leftMargin: Theme.margin
        Layout.rightMargin: Theme.margin
        Layout.topMargin: section ? 8 : 0
        spacing: Theme.spacingL
        Label {
            textFormat: Text.PlainText
            text: parent.title
            font: parent.section ? Theme.sectionFont : Theme.headingFont
        }
    }

    component SettingsRow: RowLayout {
        property string label
        property string value
        Layout.fillWidth: true
        spacing: Theme.spacingXl
        Label {
            textFormat: Text.PlainText
            text: parent.label
            color: Theme.secondaryText
            Layout.preferredWidth: 150
        }
        Label {
            textFormat: Text.PlainText
            text: parent.value
            Layout.fillWidth: true
            elide: Text.ElideMiddle
        }
    }
}
