// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// Settings in pages (Apple §20.4.2): Account, Library, Storage, Server features, About. A window of its own, as the
/// Settings of Windows and Mac apps and GNOME's preferences window are.
ApplicationWindow {
    id: settings
    width: 760
    height: 540
    minimumWidth: 600
    minimumHeight: 420
    title: Theme.isGnome ? qsTr("Preferences") : qsTr("Settings")
    color: Theme.contentBackground
    flags: Qt.Dialog

    property int page: 0

    RowLayout {
        anchors.fill: parent
        spacing: 0

        Rectangle {
            Layout.fillHeight: true
            Layout.preferredWidth: 200
            color: Theme.sidebarBackground
            ColumnLayout {
                anchors.fill: parent
                anchors.topMargin: 12
                spacing: 1
                Repeater {
                    model: [
                        { title: qsTr("Account"), icon: "account" },
                        { title: qsTr("Library"), icon: "library" },
                        { title: qsTr("Storage"), icon: "download" },
                        { title: qsTr("Server"), icon: "info" }
                    ].concat(ShellIntegration.available ? [{ title: qsTr("File Manager"), icon: "folder" }] : []) // feat/qt-upload
                    delegate: SidebarRow {
                        required property var modelData
                        required property int index
                        text: modelData.title
                        iconId: modelData.icon
                        selected: settings.page === index
                        onClicked: settings.page = index
                    }
                }
                Item { Layout.fillHeight: true }
            }
        }
        Rectangle { Layout.fillHeight: true; implicitWidth: 1; color: Theme.separator }

        ScrollView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentWidth: availableWidth

            ColumnLayout {
                width: parent.width
                spacing: 16

                Item { implicitHeight: 8 }

                // Account
                SettingsGroup {
                    visible: settings.page === 0
                    title: qsTr("Account")
                    SettingsRow { label: qsTr("Name"); value: App.session ? App.session.displayName : "" }
                    SettingsRow { label: qsTr("User"); value: App.session ? App.session.userId : "" }
                    SettingsRow { label: qsTr("Server"); value: App.session ? App.session.serverUrl : "" }
                    RowLayout {
                        spacing: 8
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
                    visible: settings.page === 1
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
                        checked: window.commands.squareTiles.checked
                        onToggled: window.commands.squareTiles.trigger()
                    }
                    Button {
                        text: qsTr("Sync Now")
                        onClicked: App.session.syncNow()
                    }
                }

                // Storage
                SettingsGroup {
                    visible: settings.page === 2
                    title: qsTr("Storage")
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        text: qsTr("Previews and recently viewed originals are kept on this computer so the library opens fast and works offline. They are removed automatically, least recently used first.")
                    }
                    Button {
                        text: qsTr("Clear Cache")
                        onClicked: clearDialog.open()
                    }
                }

                // Server features
                SettingsGroup {
                    visible: settings.page === 3
                    title: qsTr("Server")
                    SettingsRow { label: qsTr("Nextcloud"); value: App.session ? App.session.features.serverVersion || "" : "" }
                    SettingsRow { label: qsTr("Photos app"); value: App.session ? App.session.features.photosAppVersion || qsTr("Unknown") : "" }
                    Label {
                        Layout.topMargin: 8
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
                            required property var modelData
                            Layout.fillWidth: true
                            Label { text: modelData[1]; Layout.fillWidth: true }
                            Label {
                                readonly property bool on: App.session && App.session.features[modelData[0]] === true
                                text: on ? qsTr("Available") : qsTr("Not available")
                                color: on ? (Theme.dark ? "#57e389" : "#26a269") : Theme.tertiaryText
                            }
                        }
                    }
                    Button {
                        Layout.topMargin: 8
                        text: qsTr("Check Again")
                        onClicked: App.session.detectFeatures()
                    }
                }

                // File manager (Linux; SPEC §8.4; feat/qt-upload): the upload actions for GNOME Files and Dolphin.
                SettingsGroup {
                    visible: settings.page === 4
                    title: qsTr("File Manager")
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        text: qsTr("Add “Upload to Nextcloud Photos” to your file manager, for the photos and folders you select. Every file manager also offers “Open with Nextcloud Photos” for photos and videos.")
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 12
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
                        spacing: 12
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

                Item { implicitHeight: 16 }
            }
        }
    }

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
        Layout.fillWidth: true
        Layout.leftMargin: Theme.margin
        Layout.rightMargin: Theme.margin
        spacing: 10
        Label {
            text: parent.title
            font: Theme.headingFont
        }
    }

    component SettingsRow: RowLayout {
        property string label
        property string value
        Layout.fillWidth: true
        spacing: 12
        Label {
            text: parent.label
            color: Theme.secondaryText
            Layout.preferredWidth: 150
        }
        Label {
            text: parent.value
            Layout.fillWidth: true
            elide: Text.ElideMiddle
        }
    }
}
