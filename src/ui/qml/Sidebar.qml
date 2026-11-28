// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// The slim sidebar of the Apple Mac app (SPEC §6.3, Apple §19.1): Library, Favorites, People, Places; Albums (top
/// albums, All Albums, Shared); Utilities; the account at the bottom.
Rectangle {
    id: sidebar

    signal navigateRequested(string target, var args)
    property string highlight: "library"
    property bool utilitiesOpen: false
    // Discover: a utility opened elsewhere (menu, link) shows its row.
    onHighlightChanged: if (["folders", "tags", "archive"].indexOf(highlight) >= 0) utilitiesOpen = true

    color: Theme.sidebarBackground

    function focusSearch() {
        searchField.forceActiveFocus()
        searchField.selectAll()
    }

    // Discover: sets the field without starting another search.
    property bool settingText: false
    function setSearchText(text) {
        settingText = true
        searchField.text = text
        settingText = false
    }

    function go(target, args) {
        highlight = target === "album" ? args.albumId : target
        navigateRequested(target, args || {})
    }

    AlbumModel {
        id: topAlbums
        session: App.session
        kind: "own"
        limit: 8
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // linux-polish: on GNOME the sidebar has a header bar of its own (as in libadwaita's split views): the window
        // buttons GNOME puts at the start, the app's name and the primary menu (☰); it moves the window too.
        Item {
            Layout.fillWidth: true
            implicitHeight: Theme.headerHeight
            visible: Theme.isGnome
            CsdDragArea { anchors.fill: parent }
            Label {
                // Centred on the bar while it fits between the two sides, else in the room left; hidden rather than cut.
                readonly property real side: Math.max(sidebarStartControls.visible ? sidebarStartControls.width : 0, sidebarMenuButton.width) + 12
                anchors.centerIn: parent
                anchors.horizontalCenterOffset: implicitWidth <= parent.width - 2 * side ? 0
                    : ((sidebarStartControls.visible ? sidebarStartControls.width : 0) - sidebarMenuButton.width) / 2
                visible: implicitWidth <= parent.width - (sidebarStartControls.visible ? sidebarStartControls.width : 0) - sidebarMenuButton.width - 36
                text: qsTr("Photos")
                font: Theme.titleFont
            }
            CsdWindowControls {
                id: sidebarStartControls
                anchors.left: parent.left
                anchors.leftMargin: 6
                anchors.verticalCenter: parent.verticalCenter
                visible: Csd.enabled && !!Window.window && (Window.window.flags & Qt.FramelessWindowHint) !== 0
                buttons: Csd.startButtons
            }
            HeaderButton {
                id: sidebarMenuButton
                anchors.right: parent.right
                anchors.rightMargin: 6
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("Main Menu")
                iconId: "menu"
                onClicked: sidebarMenu.popup(this, width - sidebarMenu.width, height)
                PrimaryMenu { id: sidebarMenu }
            }
        }

        // Search: the AutoSuggestBox position of Windows' NavigationView, KDE's search field, GNOME's sidebar search.
        TextField {
            id: searchField
            Layout.fillWidth: true
            Layout.margins: Theme.isWindows ? 12 : 10
            Layout.topMargin: Theme.isGnome ? 0 : (Theme.isWindows ? 12 : 10) // linux-polish: below the GNOME header bar
            Layout.bottomMargin: 6
            placeholderText: qsTr("Search")
            selectByMouse: true
            leftPadding: 30
            Icon {
                iconId: "search"
                size: 15
                color: Theme.secondaryText
                anchors.left: parent.left
                anchors.leftMargin: 9
                anchors.verticalCenter: parent.verticalCenter
            }
            // Discover: Return applies what the words were understood as (chips).
            onAccepted: { searchTimer.stop(); sidebar.go("search", { text: text.trim(), submit: true }) }
            onTextChanged: if (!sidebar.settingText) searchTimer.restart()
            Keys.onEscapePressed: { text = ""; sidebar.go("library", {}) }
            Timer {
                id: searchTimer
                interval: 350
                onTriggered: {
                    if (searchField.text.trim().length >= 2)
                        sidebar.go("search", { text: searchField.text.trim() })
                    else if (searchField.text.length === 0 && sidebar.highlight === "search")
                        sidebar.go("search", { text: "" }) // Discover: the chips stay
                }
            }
        }

        Flickable {
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentHeight: rows.implicitHeight + 12
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

            ColumnLayout {
                id: rows
                width: parent.width
                spacing: Theme.isGnome ? 2 : 1

                SidebarRow {
                    text: qsTr("Library")
                    iconId: "library"
                    selected: sidebar.highlight === "library"
                    onClicked: sidebar.go("library", {})
                }
                SidebarRow {
                    text: qsTr("Favorites")
                    iconId: "favorite"
                    selected: sidebar.highlight === "favorites"
                    count: App.session && App.session.summary.favorites ? App.session.summary.favorites.toLocaleString(Qt.locale(), "f", 0) : ""
                    onClicked: sidebar.go("favorites", {})
                }
                // Discover: memories (SPEC §6.3, Apple §7.12).
                SidebarRow {
                    text: qsTr("Memories")
                    iconId: "memories"
                    visible: !!App.session
                    selected: sidebar.highlight === "memories"
                    onClicked: sidebar.go("memories", {})
                }
                // Discover: People when the server has Recognize.
                SidebarRow {
                    text: qsTr("People")
                    iconId: "people"
                    visible: !!App.session && !!App.session.features.recognize
                    selected: sidebar.highlight === "people"
                    onClicked: sidebar.go("people", {})
                }
                // Places needs no server feature: the map comes from the photos' GPS data (Apple §19.1).
                SidebarRow {
                    text: qsTr("Places")
                    iconId: "place"
                    visible: !!App.session
                    selected: sidebar.highlight === "places"
                    onClicked: sidebar.go("places", {})
                }
                // delight-b: travel, then and now, stickers, weekly prompt, family library (SPEC §15.6, §15.8.2, §16.7).
                Repeater {
                    model: !App.session ? [] : [{ target: "travel", text: qsTr("Travel"), icon: "globe" },
                                                { target: "thenNow", text: qsTr("Then and Now"), icon: "thennow" },
                                                { target: "stickers", text: qsTr("Stickers"), icon: "sticker" },
                                                { target: "prompts", text: qsTr("Weekly Prompt"), icon: "prompt" },
                                                { target: "family", text: qsTr("Family Library"), icon: "family" }]
                    delegate: SidebarRow {
                        required property var modelData
                        text: modelData.text
                        iconId: modelData.icon
                        selected: sidebar.highlight === modelData.target
                        onClicked: sidebar.go(modelData.target, {})
                    }
                }

                SectionCaption { text: qsTr("Albums"); visible: !!App.session && !!App.session.features.photosDAV }
                Repeater {
                    model: topAlbums
                    delegate: SidebarRow {
                        id: albumRow
                        required property string albumId
                        required property string title
                        text: title
                        iconId: "album"
                        selected: sidebar.highlight === albumId || albumDrop.active
                        onClicked: sidebar.go("album", { albumId: albumId, title: title })
                        // Files dropped on an album row: upload and add (SPEC §8.7; feat/qt-upload).
                        UploadDropArea {
                            id: albumDrop
                            anchors.fill: parent
                            showOverlay: false
                            albumId: albumRow.albumId
                            albumTitle: albumRow.title
                        }
                    }
                }
                // Discover: smart albums kept on this device (Apple SR-5).
                Repeater {
                    model: SmartAlbumModel { session: App.session }
                    delegate: SidebarRow {
                        required property string smartAlbumId
                        required property string name
                        text: name
                        iconId: "search"
                        selected: sidebar.highlight === "smart:" + smartAlbumId
                        onClicked: {
                            sidebar.highlight = "smart:" + smartAlbumId
                            sidebar.navigateRequested("smartAlbum", { smartAlbumId: smartAlbumId })
                        }
                    }
                }
                SidebarRow {
                    text: qsTr("All Albums")
                    iconId: "grid"
                    visible: !!App.session && !!App.session.features.photosDAV
                    selected: sidebar.highlight === "albums"
                    onClicked: sidebar.go("albums", {})
                }
                SidebarRow {
                    text: qsTr("Shared")
                    iconId: "shared"
                    visible: !!App.session && !!App.session.features.photosDAV
                    selected: sidebar.highlight === "shared"
                    onClicked: sidebar.go("shared", {})
                }

                SectionCaption {
                    text: qsTr("Utilities")
                    collapsible: true
                    open: sidebar.utilitiesOpen
                    onToggled: sidebar.utilitiesOpen = !sidebar.utilitiesOpen
                }
                // Discover: Folders and Tags.
                SidebarRow {
                    text: qsTr("Folders")
                    iconId: "folder"
                    visible: sidebar.utilitiesOpen
                    selected: sidebar.highlight === "folders"
                    onClicked: sidebar.go("folders", {})
                }
                SidebarRow {
                    text: qsTr("Tags")
                    iconId: "tag"
                    visible: sidebar.utilitiesOpen && !!App.session && !!App.session.features.systemtags
                    selected: sidebar.highlight === "tags"
                    onClicked: sidebar.go("tags", {})
                }
                SidebarRow {
                    text: qsTr("Archive")
                    iconId: "archive"
                    visible: sidebar.utilitiesOpen
                    selected: sidebar.highlight === "archive"
                    onClicked: sidebar.go("archive", {})
                }
                // core-finish: Clean up, Recently deleted
                SidebarRow {
                    text: qsTr("Clean Up")
                    iconId: "cleanup"
                    visible: sidebar.utilitiesOpen
                    selected: sidebar.highlight === "cleanup"
                    onClicked: sidebar.go("cleanup", {})
                }
                // photographer: Insights (Apple §16.5.1)
                SidebarRow {
                    text: qsTr("Insights")
                    iconId: "insights"
                    visible: sidebar.utilitiesOpen
                    selected: sidebar.highlight === "insights"
                    onClicked: sidebar.go("insights", {})
                }
                SidebarRow {
                    text: qsTr("Recently Deleted")
                    iconId: "trash"
                    visible: sidebar.utilitiesOpen && !!App.session && !!App.session.features.trashbin
                    selected: sidebar.highlight === "trash"
                    onClicked: sidebar.go("trash", {})
                }
                // Backup and connected devices (D3, SPEC §8.1.5, §8.2).
                SidebarRow {
                    text: qsTr("Backup")
                    iconId: "upload"
                    visible: sidebar.utilitiesOpen || Backup.enabled
                    selected: sidebar.highlight === "backup"
                    count: Backup.enabled && ((Backup.counts.pending || 0) + (Backup.counts.failed || 0)) > 0
                           ? ((Backup.counts.pending || 0) + (Backup.counts.failed || 0)).toLocaleString(Qt.locale(), "f", 0) : ""
                    onClicked: sidebar.go("backup", {})
                }
                Repeater {
                    model: Backup.devices
                    delegate: SidebarRow {
                        required property var modelData
                        text: modelData.label
                        iconId: "device"
                        onClicked: Backup.openImport(modelData.id)
                    }
                }
            }
        }

        // Backup summary (D3, Apple §21.1.2): only while backup is on.
        Label {
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 12
            Layout.bottomMargin: 4
            visible: Backup.enabled && text.length > 0
            text: Backup.summaryText
            color: Theme.secondaryText
            font: Theme.smallFont
            elide: Text.ElideRight
            MouseArea {
                anchors.fill: parent
                cursorShape: Qt.PointingHandCursor
                onClicked: sidebar.go("backup", {})
            }
        }

        // Uploads while they run or when some failed (SPEC §7.17; feat/qt-upload).
        AbstractButton {
            id: uploadSummary
            Layout.fillWidth: true
            Layout.leftMargin: 8
            Layout.rightMargin: 8
            Layout.bottomMargin: 4
            visible: Uploads.running || Uploads.failedCount > 0
            hoverEnabled: true
            onClicked: window.uploadController.showTransfers(uploadSummary)
            Accessible.name: Uploads.summary
            background: Rectangle {
                radius: Theme.radius
                color: uploadSummary.hovered ? Qt.rgba(Theme.text.r, Theme.text.g, Theme.text.b, 0.06) : "transparent"
            }
            contentItem: ColumnLayout {
                spacing: 4
                RowLayout {
                    Layout.leftMargin: 8
                    Layout.rightMargin: 4
                    Layout.topMargin: 4
                    spacing: 8
                    Icon {
                        iconId: "upload"
                        size: 15
                        color: Uploads.failedCount > 0 && !Uploads.running ? (Theme.isWindows ? "#c42b1c" : "#e01b24") : Theme.accent
                    }
                    Label {
                        Layout.fillWidth: true
                        text: Uploads.summary
                        font: Theme.smallFont
                        elide: Text.ElideRight
                        color: Uploads.failedCount > 0 && !Uploads.running ? (Theme.isWindows ? "#c42b1c" : "#e01b24") : Theme.text
                    }
                }
                ProgressBar {
                    Layout.fillWidth: true
                    Layout.leftMargin: 8
                    Layout.rightMargin: 8
                    Layout.bottomMargin: 4
                    visible: Uploads.running
                    value: Uploads.fraction
                }
            }
        }

        // Sync status, quiet unless something is happening.
        Label {
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 12
            Layout.bottomMargin: 4
            visible: !!App.session && text.length > 0
            text: App.session ? App.session.syncText : ""
            color: Theme.secondaryText
            font: Theme.smallFont
            elide: Text.ElideRight
        }
        Label {
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 12
            Layout.bottomMargin: 4
            visible: !!App.session && App.session.failedOperations > 0
            text: App.session ? qsTr("%n change(s) couldn't be saved", "", App.session.failedOperations) : ""
            color: Theme.isWindows ? "#c42b1c" : "#e01b24"
            font: Theme.smallFont
            elide: Text.ElideRight
            MouseArea {
                anchors.fill: parent
                cursorShape: Qt.PointingHandCursor
                onClicked: failedMenu.popup()
            }
            Menu {
                id: failedMenu
                MenuItem { text: qsTr("Try Again"); onTriggered: App.session.retryFailedOperations() }
                MenuItem { text: qsTr("Discard Changes"); onTriggered: App.session.discardFailedOperations() }
            }
        }

        Rectangle {
            Layout.fillWidth: true
            implicitHeight: 1
            color: Theme.separator
        }

        AccountRow {
            Layout.fillWidth: true
        }
    }

    component SectionCaption: Item {
        id: caption
        property alias text: label.text
        property bool collapsible: false
        property bool open: true
        signal toggled()
        Layout.fillWidth: true
        implicitHeight: Theme.isWindows ? 40 : 34
        Label {
            id: label
            anchors.left: parent.left
            anchors.leftMargin: Theme.isWindows ? 16 : 18
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 6
            font: Theme.captionFont
            color: Theme.secondaryText
        }
        Icon {
            visible: caption.collapsible
            iconId: caption.open ? "back" : "forward"
            rotation: caption.open ? -90 : 0
            size: 12
            color: Theme.secondaryText
            anchors.right: parent.right
            anchors.rightMargin: 16
            anchors.verticalCenter: label.verticalCenter
        }
        MouseArea {
            anchors.fill: parent
            enabled: caption.collapsible
            cursorShape: caption.collapsible ? Qt.PointingHandCursor : Qt.ArrowCursor
            onClicked: caption.toggled()
        }
    }
}
