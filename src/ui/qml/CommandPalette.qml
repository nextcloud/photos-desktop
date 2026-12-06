// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// The command palette (Ctrl+K / ⌘K, SPEC §6.2, Apple §16.2): one field that goes anywhere and does anything —
/// commands, destinations, albums, smart albums, places, people, tags, years, and searches typed in words.
/// A floating panel over the window; a click outside or Escape closes it.
Popup {
    id: commandPalette

    parent: Overlay.overlay
    x: Math.round((parent.width - width) / 2)
    y: Math.round(parent.height * 0.14)
    width: Math.min(600, parent.width - 48)
    height: Math.min(implicitHeight, parent.height * 0.72)
    padding: 0
    modal: true
    dim: true
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    /// Commands of the app (Commands.all) and the places it goes to, by id.
    readonly property var commandIds: ["newAlbum", "exportSelection", "selectAll", "deselectAll", "favorite", "remove", "info",
                                       "zoomIn", "zoomOut", "squareTiles", "toggleSidebar", "syncNow", "search", "fullScreen",
                                       "about", "quit", "lockNow"]
    readonly property var selectionIds: ["exportSelection", "deselectAll", "favorite", "remove"]

    function buildCommands() {
        const list = []
        for (const id of commandIds) {
            const action = Commands.all[id]
            if (!action || action.text.length === 0)
                continue
            list.push({ id: id, title: action.text.replace("&", ""), kind: "command", icon: "",
                        needsSelection: selectionIds.indexOf(id) >= 0,
                        keywords: id === "remove" ? [qsTr("trash")] : id === "favorite" ? [qsTr("heart"), qsTr("favourite")] : [] })
        }
        const places = [
            { id: "library", title: qsTr("Library"), icon: "library", keywords: [qsTr("timeline"), qsTr("all photos")] },
            { id: "favorites", title: qsTr("Favorites"), icon: "favorite", keywords: [qsTr("favourites"), qsTr("hearts")] },
            { id: "recent", title: qsTr("Recently Added"), icon: "recent", keywords: [qsTr("new"), qsTr("latest"), qsTr("uploads")] },
            { id: "memories", title: qsTr("Memories"), icon: "memories", keywords: [qsTr("on this day"), qsTr("trips")] },
            { id: "places", title: qsTr("Places"), icon: "place", keywords: [qsTr("map"), qsTr("locations")] },
            { id: "albums", title: qsTr("Albums"), icon: "album", keywords: [] },
            { id: "shared", title: qsTr("Shared Albums"), icon: "shared", keywords: [] },
            //: Noun: the Archive page (a destination to go to)
            { id: "archive", title: qsTr("Archive"), icon: "archive", keywords: [qsTr("hidden")] },
            { id: "search", title: qsTr("Search"), icon: "search", keywords: [qsTr("find")] }
        ]
        for (const p of places)
            list.push({ id: p.id, title: p.title, icon: p.icon, keywords: p.keywords, kind: "destination", needsSelection: false })
        // Settings pages by key (SettingsWindow.qml).
        const pages = [["account", qsTr("Account Settings")], ["library", qsTr("Library Settings")],
                       ["storage", qsTr("Storage Settings")], ["server", qsTr("Server Settings")],
                       ["privacy", qsTr("Privacy Settings")], ["map", qsTr("Map Settings")],
                       ["backup", qsTr("Backup Settings")], ["advanced", qsTr("Advanced Settings")]]
        for (const page of pages)
            list.push({ id: page[0], title: page[1], icon: "settings", kind: "settings", needsSelection: false,
                        keywords: [qsTr("preferences")] })
        return list
    }

    function run(row) {
        const action = entries.activate(row)
        close()
        switch (action.type) {
        case "command": {
            const command = Commands.all[action.id]
            if (command && command.enabled)
                command.trigger()
            break
        }
        case "destination":
            if (action.id === "search")
                Commands.all.search.trigger()
            else
                Navigator.navigate(action.id)
            break
        case "settings": Navigator.openSettingsPage(action.id); break
        case "album": Navigator.navigate("album", { albumId: action.albumId, title: action.title }); break
        case "smartAlbum": Navigator.navigate("smartAlbum", { smartAlbumId: action.id }); break
        case "place": Navigator.navigate("place", { name: action.name }); break
        case "search": Navigator.navigate("search", { filtersJson: action.filtersJson }); break
        case "addToAlbum":
            if (AppWindow.activeGrid && AppWindow.selection.count > 0) {
                App.session.addToAlbum(action.albumId, AppWindow.activeGrid.selectedFileIds())
                Notifier.showMessage(qsTr("Added %n item(s) to “%1”.", "", AppWindow.selection.count).arg(action.title))
            }
            break
        }
    }

    function openWith(text) {
        open()
        field.text = text || ""
    }

    CommandPaletteModel {
        id: entries
        session: App.session
        query: field.text
        hasSelection: AppWindow.selection.count > 0
    }

    onAboutToShow: {
        entries.setCommands(buildCommands())
        entries.refresh()
        field.text = ""
        list.currentIndex = 0
    }
    onOpened: field.forceActiveFocus()

    background: Rectangle {
        radius: Theme.cardRadius
        color: Theme.isWindows ? (Theme.dark ? "#2c2c2c" : "#fbfbfb") : Theme.contentBackground
        border.color: Theme.separator
        border.width: 1
    }

    contentItem: ColumnLayout {
        implicitHeight: fieldRow.implicitHeight + Math.min(list.contentHeight, 420) + 18
        spacing: 0

        RowLayout {
            id: fieldRow
            Layout.fillWidth: true
            Layout.margins: Theme.spacingXl
            spacing: Theme.spacingM
            Icon {
                iconId: "search"
                size: 18
                color: Theme.secondaryText
            }
            TextField {
                id: field
                Layout.fillWidth: true
                placeholderText: qsTr("Search or jump to…")
                font.pixelSize: Math.round(Application.font.pixelSize * 1.2)
                Accessible.name: qsTr("Command palette")
                onTextChanged: list.currentIndex = 0
                Keys.onDownPressed: list.currentIndex = Math.min(list.count - 1, list.currentIndex + 1)
                Keys.onUpPressed: list.currentIndex = Math.max(0, list.currentIndex - 1)
                Keys.onReturnPressed: if (list.count > 0) commandPalette.run(list.currentIndex)
                Keys.onEnterPressed: if (list.count > 0) commandPalette.run(list.currentIndex)
            }
        }
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: 1
            color: Theme.separator
        }
        ListView {
            // d8-quality: the search field above moves through the list with Up/Down and runs with Return.
            property string a11yKeyboardAlternative: qsTr("Up, Down and Return in the search field")
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredHeight: Math.min(contentHeight, 420)
            Layout.topMargin: Theme.spacingXs
            Layout.bottomMargin: Theme.spacingXs
            clip: true
            model: entries
            highlightMoveDuration: 0
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            delegate: ItemDelegate {
                id: entry
                required property int index
                required property string title
                required property string subtitle
                required property string iconId
                required property string kindLabel
                width: ListView.view.width
                highlighted: ListView.isCurrentItem
                hoverEnabled: true
                onHoveredChanged: if (hovered && Theme.isMac) list.currentIndex = index
                onClicked: commandPalette.run(index)
                Accessible.name: [title, subtitle, kindLabel].filter(s => s.length > 0).join(", ")
                contentItem: RowLayout {
                    spacing: Theme.spacingL
                    Icon {
                        iconId: entry.iconId
                        size: 16
                        color: entry.highlighted && Theme.isMac ? Theme.textOnAccent : Theme.secondaryText
                    }
                    Label {
                        textFormat: Text.PlainText
                        text: entry.title
                        elide: Text.ElideRight
                        color: entry.highlighted && Theme.isMac ? Theme.textOnAccent : Theme.text
                        Layout.fillWidth: entry.subtitle.length === 0
                    }
                    Label {
                        textFormat: Text.PlainText
                        visible: entry.subtitle.length > 0
                        text: entry.subtitle
                        elide: Text.ElideRight
                        color: entry.highlighted && Theme.isMac ? Theme.textOnAccent : Theme.secondaryText // d8-quality: contrast on the selection
                        font: Theme.smallFont
                        Layout.fillWidth: true
                    }
                    Label {
                        textFormat: Text.PlainText
                        text: entry.kindLabel
                        color: entry.highlighted && Theme.isMac ? Theme.textOnAccent : Theme.tertiaryText
                        font: Theme.smallFont
                    }
                }
                background: Rectangle {
                    anchors.fill: parent
                    anchors.leftMargin: Theme.spacingS
                    anchors.rightMargin: Theme.spacingS
                    radius: Theme.radius
                    color: entry.highlighted ? (Theme.isMac ? Theme.accentFill : Theme.selectionFill)
                                             : (entry.hovered ? Theme.placeholder : "transparent")
                }
            }
        }
    }
}
