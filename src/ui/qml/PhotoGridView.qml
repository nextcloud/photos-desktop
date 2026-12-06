// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// The grid with its scrolling, sticky month, year scrubber, empty state and context menu (SPEC §6.4).
Item {
    id: view

    property alias model: grid.model
    property alias grid: grid
    property alias sectionHeaders: grid.sectionHeaders
    property string emptyTitle: qsTr("No photos yet")
    property string emptyText: ""
    property string albumId: ""
    /// Extra items in the context menu (MenuItem) of the page.
    property list<QtObject> extraMenuItems

    readonly property bool loading: !grid.model || !grid.model.loaded
    /// How far the grid is scrolled (the Library folds its memories strip away once the timeline scrolls).
    readonly property alias contentY: flick.contentY

    /// capture: a local photo that is not backed up yet opens in the local viewer (SPEC §7.17.5, SPEC-2026-11-27 §8.5).
    function activate(index) {
        const fileId = grid.model ? grid.model.fileIdAt(index) : 0
        if (fileId < 0) {
            const path = Backup.library.pathFor(fileId)
            if (path.length > 0)
                window.uploadController.openLocal([path])
            return
        }
        window.openViewer(grid.model, index)
    }

    /// The selection's menus for the page header's selection bar: all commands, and "Add to Album".
    function openSelectionMenu(item) {
        contextMenu.index = -1
        contextMenu.popup(item, 0, item.height)
    }
    function openAlbumMenu(item) {
        albumPicker.popup(item, 0, item.height)
    }
    /// The web link of the one selected item, on the clipboard.
    function copySelectionLink() {
        if (grid.selectionCount === 1 && App.session)
            App.copyText(App.session.webUrl(grid.selectedFileIds()[0]))
    }

    // d8-quality: the room for a classic scroll bar (Windows, KDE) is decided after the layout, not in the grid's width
    // binding: the width changes the layout, the layout the scroll bar, the scroll bar the width (the binding loop seen
    // on the Folders and Person pages). Stable: with the room the grid only gets taller.
    property bool scrollRoom: false
    function updateScrollRoom() { scrollRoom = !Theme.isMac && !Theme.isGnome && grid.contentHeight > flick.height + 1 }
    // A grid at its top stays there when it is laid out anew (the window or the sidebar changes width, a scroll bar
    // appears): PhotoGrid keeps the photo in the middle of the view where it was and asked for a scroll of a few
    // pixels, which left the first date header cut off under the page header or the memories strip.
    property bool keepTop: false
    Connections {
        target: grid
        function onLayoutChanged() {
            view.keepTop = flick.contentY <= 0
            Qt.callLater(() => view.keepTop = false)
            Qt.callLater(view.updateScrollRoom)
        }
    }
    onHeightChanged: Qt.callLater(updateScrollRoom)

    Flickable {
        id: flick
        anchors.fill: parent
        contentWidth: width
        contentHeight: Math.max(grid.contentHeight, height)
        boundsBehavior: Flickable.StopAtBounds
        flickableDirection: Flickable.VerticalFlick
        clip: true
        // Desktop scrolling: wheel and touchpad scroll, mouse drags select.
        interactive: true
        pressDelay: 0
        ScrollBar.vertical: ScrollBar {
            id: scrollBar
            policy: ScrollBar.AsNeeded
            minimumSize: 0.04
        }

        PhotoGrid {
            id: grid
            // d8-quality: exposed as a list whose tiles are its items (PhotoGridAccessible).
            Accessible.role: Accessible.List
            Accessible.name: qsTr("Photos")
            /// The view around this grid: the page header's selection bar opens its menus (PageHeader.qml).
            readonly property Item gridView: view
            y: flick.contentY
            width: flick.width - (view.scrollRoom ? scrollBar.width : 0)
            height: flick.height
            contentY: flick.contentY
            topMargin: 4
            zoomLevel: appSettings.zoomLevel
            squareTiles: appSettings.squareTiles
            spacing: Theme.gridSpacing
            headerHeight: Theme.gridHeaderHeight
            textColor: Theme.text
            secondaryTextColor: Theme.secondaryText
            placeholderColor: Theme.placeholder
            accentColor: Theme.accentFill // d8-quality: the white tick keeps 5:1 on it
            headerFont: Theme.sectionFont
            focus: true
            onZoomLevelChanged: appSettings.zoomLevel = zoomLevel
            onScrollRequested: y => {
                if (view.keepTop)
                    view.keepTop = false // the scroll that follows a new layout (see keepTop)
                else
                    flick.contentY = Math.max(0, Math.min(y, flick.contentHeight - flick.height))
            }
            onActivated: index => view.activate(index)
            onQuickLookRequested: index => window.openViewer(grid.model, index)
            onDeleteRequested: window.commands.remove.trigger()
            // Drag the selection out as files (SPEC §6.4; feat/qt-upload).
            onDragRequested: if (App.session) PhotoDrag.start(grid, App.session, grid.selectedFileIds())
            onContextMenuRequested: (index, x, y) => {
                contextMenu.index = index
                contextMenu.popup(grid, x, y)
            }
            // photographer: P X U 0–5 rate the selection, C compares (Apple §15.2); before the grid's own keys.
            Keys.onPressed: event => { if (window.cull && window.cull.gridKey(event, grid)) event.accepted = true }
        }
    }

    // Pinch on touchpads and touch screens zooms the grid.
    PinchHandler {
        target: null
        property real start: 1
        onActiveChanged: start = activeScale
        onActiveScaleChanged: {
            if (activeScale / start > 1.25) { grid.zoomIn(); start = activeScale }
            else if (activeScale / start < 0.8) { grid.zoomOut(); start = activeScale }
        }
    }

    // The month of the photos at the top, while scrolled (the header that scrolled away). Opaque: a see-through bar
    // over the first row looked like dimmed photos rather than a heading.
    Rectangle {
        visible: grid.sectionHeaders && grid.stickyTitle.length > 0 && flick.contentY > Theme.gridHeaderHeight
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.rightMargin: scrollBar.visible ? scrollBar.width : 0
        height: 36
        color: Theme.contentBackground
        Label {
            textFormat: Text.PlainText
            anchors.verticalCenter: parent.verticalCenter
            anchors.left: parent.left
            anchors.leftMargin: 4 // where the grid draws its headers
            text: grid.stickyTitle
            font: Theme.sectionFont
        }
        Rectangle {
            anchors.bottom: parent.bottom
            width: parent.width
            height: 1
            color: Theme.separator
        }
    }

    // Year labels beside the scroll bar while scrolling (the date scrubber, Apple §6.4).
    Item {
        id: scrubber
        anchors.right: parent.right
        anchors.rightMargin: scrollBar.width + 6
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        width: 60
        opacity: flick.moving || scrollBar.pressed ? 1 : 0
        visible: opacity > 0 && grid.sectionHeaders && flick.contentHeight > flick.height * 3
        Behavior on opacity { NumberAnimation { duration: 250 } }
        // Year labels that would overlap the one above are left out; the newest and oldest stay.
        function placed() {
            const years = grid.years
            const result = []
            let last = -100
            for (let i = 0; i < years.length; ++i) {
                const y = years[i].fraction * Math.max(0, scrubber.height - 22)
                if (y - last >= 24 || i === years.length - 1) {
                    if (i === years.length - 1 && result.length > 0 && y - result[result.length - 1].y < 24)
                        result.pop()
                    result.push({ year: years[i].year, y: y })
                    last = y
                }
            }
            return result
        }
        Repeater {
            model: scrubber.visible ? scrubber.placed() : []
            delegate: Label {
                textFormat: Text.PlainText
                required property var modelData
                y: modelData.y
                anchors.right: parent.right
                text: modelData.year
                font: Theme.smallFont
                padding: 3
                leftPadding: 6
                rightPadding: 6
                background: Rectangle {
                    radius: height / 2
                    color: Qt.rgba(Theme.palette.window.r, Theme.palette.window.g, Theme.palette.window.b, 0.9)
                    border.color: Theme.separator
                }
            }
        }
    }

    // Empty and loading states (SPEC §6.6).
    ColumnLayout {
        anchors.centerIn: parent
        width: Math.min(parent.width - 48, 420)
        visible: !view.loading && grid.model && grid.model.count === 0
        spacing: 10
        Icon {
            Layout.alignment: Qt.AlignHCenter
            iconId: "library"
            size: 56
            color: Theme.tertiaryText
        }
        Label {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            text: App.session && App.session.syncState === 1 ? qsTr("Loading your library…") : view.emptyTitle
            font: Theme.titleFont
            wrapMode: Text.Wrap
        }
        Label {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            visible: text.length > 0
            text: App.session && App.session.syncState === 1 ? App.session.syncText : view.emptyText
            color: Theme.secondaryText
            wrapMode: Text.Wrap
        }
    }
    BusyIndicator {
        anchors.centerIn: parent
        running: view.loading
        visible: running
    }

    // Files and folders from a file manager: upload, and add to the album shown (SPEC §6.4; feat/qt-upload).
    UploadDropArea {
        anchors.fill: parent
        albumId: view.albumId
        albumTitle: view.albumId.length > 0 && App.session ? (App.session.album(view.albumId).title || "") : ""
    }
    Rectangle {
        visible: PhotoDrag.preparing
        anchors.bottom: parent.bottom
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottomMargin: 80
        width: prepareLabel.implicitWidth + 32
        height: 36
        radius: 18
        color: Theme.dark ? "#3a3a3c" : "#2c2c2e"
        Label {
            id: prepareLabel
            textFormat: Text.PlainText
            anchors.centerIn: parent
            color: "white"
            text: qsTr("Downloading %1 of %2 for the drop…").arg(Math.min(PhotoDrag.prepared + 1, PhotoDrag.total)).arg(PhotoDrag.total)
        }
    }
    Connections {
        target: PhotoDrag
        function onMessage(text) { window.showMessage(text) }
    }

    Menu {
        id: contextMenu
        property int index: -1
        readonly property int selected: grid.selectionCount
        // capture: local photos that are not backed up yet among the selection (SPEC §7.17.5).
        property int localSelected: 0
        onAboutToShow: localSelected = Backup.library.localCount(grid.selectedFileIds())
        MenuItem {
            text: qsTr("Open")
            visible: contextMenu.index >= 0
            height: visible ? implicitHeight : 0
            onTriggered: view.activate(contextMenu.index)
        }
        MenuItem {
            text: qsTr("Back Up Now")
            visible: contextMenu.localSelected > 0
            height: visible ? implicitHeight : 0
            enabled: Backup.enabled
            onTriggered: {
                const n = Backup.backUpSelection(grid.selectedFileIds())
                window.showMessage(qsTr("Backing up %n photo(s) first.", "", n))
            }
        }
        MenuSeparator { visible: contextMenu.index >= 0 }
        MenuItem { action: window.commands.favorite }
        AddToAlbumMenu {}
        // photographer: ratings and flags, culling view, compare, similar photos, external editors (Apple §15.2, §15.5).
        CullRatingMenu { targets: () => grid.selectedFileIds(); enabled: contextMenu.selected > 0 }
        CullFlagMenu { targets: () => grid.selectedFileIds(); enabled: contextMenu.selected > 0 }
        MenuItem { action: window.commands.cullingView }
        MenuItem {
            action: window.commands.compare
            visible: contextMenu.selected >= 2
            height: visible ? implicitHeight : 0
        }
        MenuItem {
            action: window.commands.showSimilar
            visible: contextMenu.selected === 1
            height: visible ? implicitHeight : 0
        }
        CullEditMenu { target: () => window.cull ? window.cull.photoTarget() : 0; enabled: contextMenu.selected === 1 }
        MenuSeparator {}
        // Discover: tags on the selection.
        MenuItem {
            text: qsTr("Tags…")
            visible: !!App.session && !!App.session.features.systemtags
            height: visible ? implicitHeight : 0
            enabled: contextMenu.selected > 0
            onTriggered: window.openTags(grid.selectedFileIds())
        }
        MenuItem {
            text: qsTr("Remove from Album")
            visible: view.albumId.length > 0
            height: visible ? implicitHeight : 0
            onTriggered: App.session.removeFromAlbum(view.albumId, grid.selectedFileIds())
        }
        MenuItem {
            text: qsTr("Use as Album Cover")
            visible: view.albumId.length > 0 && contextMenu.selected === 1 && !!App.session && !!App.session.features.albumCover
            height: visible ? implicitHeight : 0
            onTriggered: App.session.setAlbumCover(view.albumId, grid.selectedFileIds()[0])
        }
        // share-offline: keep the selection on this computer (SPEC §7.19).
        MenuItem {
            text: qsTr("Make Available Offline")
            icon.name: Theme.iconName("available-offline")
            icon.source: Theme.iconSource("available-offline")
            enabled: contextMenu.selected > 0 && !!App.session
            onTriggered: {
                App.session.offline.pinSelection(grid.selectedFileIds())
                window.showMessage(qsTr("%n item(s) will be kept on this computer.", "", contextMenu.selected))
            }
        }
        // core-finish: date and location
        MenuSeparator {}
        MenuItem {
            text: qsTr("Adjust Date & Time…")
            enabled: contextMenu.selected > 0
            onTriggered: window.adjustDate(grid.selectedFileIds())
        }
        MenuItem {
            text: qsTr("Adjust Location…")
            enabled: contextMenu.selected > 0
            onTriggered: window.adjustLocation(grid.selectedFileIds())
        }
        // organize: batch fixes, GPX geotagging (Apple §16.4.2, §16.4.3)
        MenuItem {
            text: qsTr("Set Location from Photo…")
            enabled: contextMenu.selected > 0
            onTriggered: window.organize.placeFromPhoto(grid.selectedFileIds())
        }
        MenuItem {
            text: qsTr("Geotag from GPS Track…")
            enabled: contextMenu.selected > 0
            onTriggered: window.organize.geotag(grid.selectedFileIds())
        }
        MenuItem {
            text: qsTr("Rename…")
            enabled: contextMenu.selected > 0
            onTriggered: window.organize.rename(grid.selectedFileIds())
        }
        // delight-b: collage, postcard, sticker (Apple §15.8.3, §16.7.1, §15.8.2)
        MenuSeparator {}
        MenuItem { action: window.commands.createCollage }
        MenuItem { action: window.commands.sendPostcard; visible: contextMenu.selected === 1; height: visible ? implicitHeight : 0 }
        MenuItem { action: window.commands.makeSticker; visible: contextMenu.selected === 1; height: visible ? implicitHeight : 0 }
        MenuSeparator {}
        MenuItem { action: window.commands.exportSelection }
        MenuItem {
            text: qsTr("Open in Browser")
            visible: contextMenu.selected === 1
            height: visible ? implicitHeight : 0
            onTriggered: App.session.openInBrowser(grid.selectedFileIds()[0])
        }
        MenuItem {
            text: qsTr("Copy Link")
            visible: contextMenu.selected === 1
            height: visible ? implicitHeight : 0
            onTriggered: view.copySelectionLink()
        }
        MenuSeparator {}
        MenuItem {
            text: grid.model && grid.model.source === "archive" ? qsTr("Unarchive") : qsTr("Archive")
            enabled: contextMenu.selected > 0
            onTriggered: App.session.archiveItems(grid.selectedFileIds(), !(grid.model && grid.model.source === "archive"))
        }
        MenuItem { action: window.commands.remove }
    }

    AddToAlbumMenu { id: albumPicker }

    /// "Add to Album": a new album or one of the albums used last. In the context menu and behind the header's button.
    component AddToAlbumMenu: Menu {
        id: albumMenu
        title: qsTr("Add to Album")
        enabled: grid.selectionCount > 0 && !!App.session && !!App.session.features.photosDAV
        MenuItem {
            text: qsTr("New Album…")
            onTriggered: {
                newAlbumDialog.pendingFileIds = grid.selectedFileIds()
                newAlbumDialog.open()
            }
        }
        MenuSeparator {}
        Repeater {
            model: albumMenu.opened && App.session ? App.session.recentAlbums(10) : []
            delegate: MenuItem {
                required property var modelData
                text: modelData.title
                onTriggered: {
                    const count = grid.selectionCount
                    App.session.addToAlbum(modelData.id, grid.selectedFileIds())
                    window.showMessage(qsTr("Added %n item(s) to “%1”.", "", count).arg(modelData.title))
                }
            }
        }
    }
}
