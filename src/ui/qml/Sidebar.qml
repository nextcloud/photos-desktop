// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// The slim sidebar of the Apple Mac app (SPEC §6.3, Apple §19.1): Library, Favorites, Places; Albums (top albums,
/// All Albums, Shared); Utilities; the account at the bottom.
Rectangle {
    id: sidebar

    signal navigateRequested(string target, var args)
    property string highlight: "library"
    property bool utilitiesOpen: false

    color: Theme.sidebarBackground

    function focusSearch() {
        searchField.forceActiveFocus()
        searchField.selectAll()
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

        // Search: the AutoSuggestBox position of Windows' NavigationView, KDE's search field, GNOME's sidebar search.
        TextField {
            id: searchField
            Layout.fillWidth: true
            Layout.margins: Theme.isWindows ? 12 : 10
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
            onAccepted: if (text.trim().length > 0) sidebar.go("search", { text: text.trim() })
            onTextChanged: searchTimer.restart()
            Keys.onEscapePressed: { text = ""; sidebar.go("library", {}) }
            Timer {
                id: searchTimer
                interval: 350
                onTriggered: {
                    if (searchField.text.trim().length >= 2)
                        sidebar.go("search", { text: searchField.text.trim() })
                    else if (searchField.text.length === 0 && sidebar.highlight === "search")
                        sidebar.go("library", {})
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
                SidebarRow {
                    text: qsTr("Places")
                    iconId: "place"
                    visible: !!App.session && !!App.session.features.places
                    selected: sidebar.highlight === "places"
                    onClicked: sidebar.go("places", {})
                }

                SectionCaption { text: qsTr("Albums"); visible: !!App.session && !!App.session.features.photosDAV }
                Repeater {
                    model: topAlbums
                    delegate: SidebarRow {
                        required property string albumId
                        required property string title
                        text: title
                        iconId: "album"
                        selected: sidebar.highlight === albumId
                        onClicked: sidebar.go("album", { albumId: albumId, title: title })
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
                SidebarRow {
                    text: qsTr("Archive")
                    iconId: "archive"
                    visible: sidebar.utilitiesOpen
                    selected: sidebar.highlight === "archive"
                    onClicked: sidebar.go("archive", {})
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
