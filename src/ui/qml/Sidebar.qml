// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// The slim sidebar of the Apple Mac app (SPEC §6.2, Apple §19.1): Library, Recently Added, Favorites, Memories, People,
/// Places; Albums (All Albums, Shared, then pinned albums and the few changed last); More (collapsed: the library's tools,
/// then the pages to create and explore); the account at the bottom.
Rectangle {
    id: sidebar

    signal navigateRequested(string target, var args)
    property string highlight: "library"
    property bool utilitiesOpen: false
    // Discover: a utility opened elsewhere (menu, link) shows its row.
    onHighlightChanged: if (sidebarLayout.utilityRows.indexOf(highlight) >= 0) utilitiesOpen = true // d8-quality: any utility row

    color: Theme.sidebarBackground

    function focusSearch() {
        searchField.forceActiveFocus()
        searchField.selectAll()
    }

    // Discover: sets the field without starting another search.
    property bool settingText: false
    // What the Search page searches for once the words became chips ("2025 · Lisbon"): shown in the empty field, so the
    // field and the page never seem to disagree.
    property string searchSummary: ""
    function setSearchText(text) {
        settingText = true
        searchField.text = text
        settingText = false
    }

    /// The page of a row; the row shown as current follows from the route (MainView.routes).
    function go(target, args) {
        navigateRequested(target, args || {})
    }

    AlbumModel {
        id: topAlbums
        session: App.session
        kind: "own"
        limit: 5 // SPEC §6.2: the albums changed last; the others are a click away in All Albums
    }
    SmartAlbumModel { id: smartAlbums; session: App.session }

    // d8-quality: the editable sidebar (Apple §19.1), per account.
    property alias layout: sidebarLayout
    property alias rowsColumn: rows // memory-perf: the rows (automation of drag to reorder)
    SidebarLayoutModel {
        id: sidebarLayout
        accountId: App.session ? App.session.accountId : ""
    }
    function editSidebar() { editDialog.open() }
    readonly property var rowSpecs: ({
        library: { text: qsTr("Library"), icon: "library" },
        recent: { text: qsTr("Recently Added"), icon: "recent" },
        favorites: { text: qsTr("Favorites"), icon: "favorite" },
        memories: { text: qsTr("Memories"), icon: "memories" },
        people: { text: qsTr("People"), icon: "people" },
        places: { text: qsTr("Places"), icon: "place" },
        travel: { text: qsTr("Travel"), icon: "globe" },
        thenNow: { text: qsTr("Then and Now"), icon: "thennow" },
        stickers: { text: qsTr("Stickers"), icon: "sticker" },
        prompts: { text: qsTr("Weekly Prompt"), icon: "prompt" },
        family: { text: qsTr("Family Library"), icon: "family" },
        folders: { text: qsTr("Folders"), icon: "folder" },
        tags: { text: qsTr("Tags"), icon: "tag" },
        archive: { text: qsTr("Archive"), icon: "archive" },
        cleanup: { text: qsTr("Clean Up"), icon: "cleanup" },
        insights: { text: qsTr("Insights"), icon: "insights" },
        trash: { text: qsTr("Recently Deleted"), icon: "trash" },
        backup: { text: qsTr("Backup"), icon: "upload" },
        smartAlbums: { text: qsTr("Smart Albums"), icon: "search" },
        albums: { text: qsTr("All Albums"), icon: "grid" },
        shared: { text: qsTr("Shared"), icon: "shared" }
    })
    /// The rows of More that are the library's tools; the others are pages to create and explore.
    readonly property var toolRows: ["folders", "tags", "archive", "trash", "cleanup", "backup"]
    /// How many rows of More are tools, when the tools come first and the other pages follow; -1 when they are mixed.
    readonly property int toolRowCount: {
        const rows = sidebarLayout.utilityRows
        let count = 0
        while (count < rows.length && toolRows.indexOf(rows[count]) >= 0)
            ++count
        for (let i = count; i < rows.length; ++i) {
            if (toolRows.indexOf(rows[i]) >= 0)
                return -1
        }
        return count
    }
    readonly property bool exploreRowsShown: sidebarLayout.utilityRows.slice(Math.max(0, toolRowCount)).some(id => rowAvailable(id))

    /// Whether the server and the session offer the row's page.
    function rowAvailable(id) {
        const features = App.session ? App.session.features : {}
        switch (id) {
        case "library": case "favorites": case "folders": case "archive": case "cleanup": case "insights": case "backup":
            return true
        case "people": return !!App.session && !!features.recognize
        case "tags": return !!App.session && !!features.systemtags
        case "trash": return !!App.session && !!features.trashbin
        case "albums": case "shared": case "smartAlbums": return !!App.session && !!features.photosDAV
        default: return !!App.session
        }
    }
    function rowCount(id) {
        if (id === "favorites")
            return App.session && App.session.summary.favorites ? App.session.summary.favorites.toLocaleString(Qt.locale(), "f", 0) : ""
        if (id === "backup") {
            const n = (Backup.counts.pending || 0) + (Backup.counts.failed || 0)
            return Backup.enabled && n > 0 ? n.toLocaleString(Qt.locale(), "f", 0) : ""
        }
        return ""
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
                anchors.leftMargin: Theme.spacingS
                anchors.verticalCenter: parent.verticalCenter
                visible: Csd.enabled && !!Window.window && (Window.window.flags & Qt.FramelessWindowHint) !== 0
                buttons: Csd.startButtons
            }
            HeaderButton {
                id: sidebarMenuButton
                anchors.right: parent.right
                anchors.rightMargin: Theme.spacingS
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
            Accessible.name: qsTr("Search") // d8-quality: the placeholder is not a name
            Layout.fillWidth: true
            Layout.margins: Theme.isWindows ? 12 : 10
            Layout.topMargin: Theme.isGnome ? 0 : (Theme.isWindows ? 12 : 10) // linux-polish: below the GNOME header bar
            Layout.bottomMargin: Theme.spacingS
            readonly property bool showsSummary: sidebar.searchSummary.length > 0 && sidebar.highlight === "search"
            placeholderText: showsSummary ? sidebar.searchSummary : qsTr("Search")
            placeholderTextColor: showsSummary ? Theme.text : palette.placeholderText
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
            acceptedButtons: Qt.NoButton // memory-perf: a mouse drag moves a row, not the list (wheel and touch scroll)
            contentHeight: rows.implicitHeight + 12
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

            ColumnLayout {
                id: rows
                width: parent.width
                spacing: Theme.isGnome ? 2 : 1

                // d8-quality: the first group and Utilities come from the editable layout (Apple §19.1).
                Repeater {
                    model: sidebarLayout.pinnedRows
                    delegate: LayoutRow { required property string modelData; rowId: modelData }
                }

                SectionCaption { text: qsTr("Albums"); visible: !!App.session && !!App.session.features.photosDAV }
                // All Albums and Shared lead the group: they stay where they are however many albums follow.
                LayoutRow { rowId: "albums"; visible: available && sidebarLayout.revision >= 0 && !sidebarLayout.isHidden("albums") }
                LayoutRow { rowId: "shared"; visible: available && sidebarLayout.revision >= 0 && !sidebarLayout.isHidden("shared") }
                // d8-quality: pinned albums first, then the albums changed last that are not pinned.
                Repeater {
                    model: !App.session ? [] : sidebarLayout.pinnedAlbums
                    delegate: AlbumRow {
                        required property string modelData
                        readonly property var album: sidebarLayout.revision >= 0 && App.session ? App.session.album(modelData) : ({})
                        albumId: modelData
                        title: album.title || ""
                        visible: title.length > 0
                    }
                }
                Repeater {
                    model: topAlbums
                    delegate: AlbumRow {
                        required property var model
                        albumId: model.albumId
                        title: model.title
                        visible: sidebarLayout.revision >= 0 && !sidebarLayout.isAlbumPinned(albumId)
                    }
                }
                // Discover: smart albums kept on this device (Apple SR-5).
                Repeater {
                    model: sidebarLayout.revision >= 0 && !sidebarLayout.isHidden("smartAlbums") ? smartAlbums : []
                    delegate: SidebarRow {
                        required property string smartAlbumId
                        required property string name
                        text: name
                        iconId: "search"
                        selected: sidebar.highlight === "smart:" + smartAlbumId
                        onClicked: sidebar.go("smartAlbum", { smartAlbumId: smartAlbumId })
                        onContextMenuRequested: rowMenu.openFor("smartAlbums", this)
                    }
                }

                SectionCaption {
                    //: Collapsible section of the sidebar with the less used pages
                    text: qsTr("More")
                    collapsible: true
                    open: sidebar.utilitiesOpen
                    visible: sidebarLayout.utilityRows.length > 0
                    onToggled: sidebar.utilitiesOpen = !sidebar.utilitiesOpen
                }
                // The library's tools first, then the pages to create and explore under a caption of their own — while
                // the rows are in these two groups (the default); an order the user made is shown as it is.
                Repeater {
                    model: sidebar.toolRowCount >= 0 ? sidebarLayout.utilityRows.slice(0, sidebar.toolRowCount) : sidebarLayout.utilityRows
                    delegate: UtilityRow { required property string modelData; rowId: modelData }
                }
                SectionCaption {
                    text: qsTr("Create and Explore")
                    minor: true
                    visible: sidebar.utilitiesOpen && sidebar.toolRowCount > 0 && sidebar.exploreRowsShown
                }
                Repeater {
                    model: sidebar.toolRowCount >= 0 ? sidebarLayout.utilityRows.slice(sidebar.toolRowCount) : []
                    delegate: UtilityRow { required property string modelData; rowId: modelData }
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

        // The list ends at a line, so a row cut off by a short window never runs into the status lines below.
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: 1
            color: Theme.separator
            visible: footerStatus.visibleChildren.length > 0
        }

        ColumnLayout {
        id: footerStatus
        Layout.fillWidth: true
        Layout.fillHeight: false // a nested layout fills by default: the list above takes the room
        Layout.topMargin: visibleChildren.length > 0 ? 6 : 0
        Layout.bottomMargin: visibleChildren.length > 0 ? 2 : 0
        spacing: 0

        // Backup summary (D3, Apple §21.1.2): only while backup is on.
        Label {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            Layout.leftMargin: Theme.spacingXxl
            Layout.rightMargin: Theme.spacingXl
            Layout.bottomMargin: Theme.spacingXs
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

        // Uploads while they run or when some failed (SPEC §7.16; feat/qt-upload).
        AbstractButton {
            id: uploadSummary
            Layout.fillWidth: true
            Layout.leftMargin: Theme.spacingM
            Layout.rightMargin: Theme.spacingM
            Layout.bottomMargin: Theme.spacingXs
            visible: Uploads.running || Uploads.failedCount > 0
            hoverEnabled: true
            onClicked: AppWindow.uploadController.showTransfers(uploadSummary)
            Accessible.name: Uploads.summary
            background: Rectangle {
                radius: Theme.radius
                color: uploadSummary.hovered ? Qt.rgba(Theme.text.r, Theme.text.g, Theme.text.b, 0.06) : "transparent"
            }
            contentItem: ColumnLayout {
                spacing: Theme.spacingXs
                RowLayout {
                    Layout.leftMargin: Theme.spacingM
                    Layout.rightMargin: Theme.spacingXs
                    Layout.topMargin: Theme.spacingXs
                    spacing: Theme.spacingM
                    Icon {
                        iconId: "upload"
                        size: 15
                        color: Uploads.failedCount > 0 && !Uploads.running ? Theme.danger : Theme.accent
                    }
                    Label {
                        textFormat: Text.PlainText
                        Layout.fillWidth: true
                        text: Uploads.summary
                        font: Theme.smallFont
                        elide: Text.ElideRight
                        color: Uploads.failedCount > 0 && !Uploads.running ? Theme.danger : Theme.text
                    }
                }
                ProgressBar {
                    Layout.fillWidth: true
                    Layout.leftMargin: Theme.spacingM
                    Layout.rightMargin: Theme.spacingM
                    Layout.bottomMargin: Theme.spacingXs
                    visible: Uploads.running
                    value: Uploads.fraction
                }
            }
        }

        // Sync status, quiet unless something is happening.
        Label {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            Layout.leftMargin: Theme.spacingXxl
            Layout.rightMargin: Theme.spacingXl
            Layout.bottomMargin: Theme.spacingXs
            visible: !!App.session && text.length > 0
            text: App.session ? App.session.syncText : ""
            color: Theme.secondaryText
            font: Theme.smallFont
            elide: Text.ElideRight
        }
        Label {
            Layout.fillWidth: true
            Layout.leftMargin: Theme.spacingXxl
            Layout.rightMargin: Theme.spacingXl
            Layout.bottomMargin: Theme.spacingXs
            visible: !!App.session && App.session.failedOperations > 0
            text: App.session ? qsTr("%n change(s) couldn't be saved", "", App.session.failedOperations) : ""
            color: Theme.danger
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
        } // footerStatus

        Rectangle {
            Layout.fillWidth: true
            implicitHeight: 1
            color: Theme.separator
        }

        AccountRow {
            Layout.fillWidth: true
        }
    }

    // d8-quality: a row of the editable layout, with its context menu (right click, the Menu key, Shift+F10).
    component LayoutRow: SidebarRow {
        property string rowId
        readonly property bool available: sidebar.rowAvailable(rowId)
        readonly property var spec: sidebar.rowSpecs[rowId] || ({ text: rowId, icon: "" })
        text: spec.text
        iconId: spec.icon
        visible: available
        selected: sidebar.highlight === rowId
        count: sidebar.rowCount(rowId)
        onClicked: sidebar.go(rowId, {})
        onContextMenuRequested: rowMenu.openFor(rowId, this)
        // memory-perf: drag to reorder within the group (Apple §19.1).
        readonly property alias dragger: rowDrag
        opacity: rowDrag.active ? 0.5 : 1
        SidebarRowDrag { id: rowDrag; row: parent; column: rows; layout: sidebarLayout }
    }

    component UtilityRow: LayoutRow {
        // Backup shows while it is on, also with More collapsed.
        visible: available && (sidebar.utilitiesOpen || (rowId === "backup" && Backup.enabled))
    }

    component AlbumRow: SidebarRow {
        id: albumRow
        property string albumId
        property string title
        text: title
        iconId: "album"
        selected: sidebar.highlight === albumId || albumDrop.active
        onClicked: sidebar.go("album", { albumId: albumId, title: title })
        onContextMenuRequested: albumMenu.openFor(albumId, this)
        // Files dropped on an album row: upload and add (SPEC §6.4; feat/qt-upload).
        UploadDropArea {
            id: albumDrop
            anchors.fill: parent
            showOverlay: false
            albumId: albumRow.albumId
            albumTitle: albumRow.title
        }
    }

    Menu {
        id: rowMenu
        property string rowId
        function openFor(id, item) {
            rowId = id
            popup(item, item.width / 2, item.height / 2)
        }
        readonly property bool inAlbumGroup: sidebarLayout.albumGroupRows.indexOf(rowId) >= 0
        MenuItem {
            text: qsTr("Pin to Sidebar")
            visible: !rowMenu.inAlbumGroup && !sidebarLayout.isPinned(rowMenu.rowId)
            height: visible ? implicitHeight : 0
            onTriggered: sidebarLayout.pin(rowMenu.rowId)
        }
        MenuItem {
            text: qsTr("Move to Utilities")
            visible: !rowMenu.inAlbumGroup && sidebarLayout.isPinned(rowMenu.rowId)
            enabled: sidebarLayout.canUnpin(rowMenu.rowId)
            height: visible ? implicitHeight : 0
            onTriggered: sidebarLayout.unpin(rowMenu.rowId)
        }
        MenuItem {
            text: qsTr("Move Up")
            visible: !rowMenu.inAlbumGroup
            height: visible ? implicitHeight : 0
            enabled: sidebarLayout.revision >= 0 && sidebarLayout.canMove(rowMenu.rowId, -1)
            onTriggered: sidebarLayout.move(rowMenu.rowId, -1)
        }
        MenuItem {
            text: qsTr("Move Down")
            visible: !rowMenu.inAlbumGroup
            height: visible ? implicitHeight : 0
            enabled: sidebarLayout.revision >= 0 && sidebarLayout.canMove(rowMenu.rowId, 1)
            onTriggered: sidebarLayout.move(rowMenu.rowId, 1)
        }
        MenuItem {
            text: qsTr("Hide from Sidebar")
            enabled: sidebarLayout.canHide(rowMenu.rowId)
            onTriggered: sidebarLayout.setHidden(rowMenu.rowId, true)
        }
        MenuSeparator {}
        MenuItem { text: qsTr("Edit Sidebar…"); onTriggered: editDialog.open() }
        MenuItem {
            text: qsTr("Restore Default Sidebar")
            enabled: !sidebarLayout.isDefault
            onTriggered: sidebarLayout.restoreDefaults()
        }
    }

    Menu {
        id: albumMenu
        property string albumId
        function openFor(id, item) {
            albumId = id
            popup(item, item.width / 2, item.height / 2)
        }
        MenuItem {
            text: sidebarLayout.revision >= 0 && sidebarLayout.isAlbumPinned(albumMenu.albumId) ? qsTr("Unpin Album") : qsTr("Pin Album to Top")
            onTriggered: sidebarLayout.isAlbumPinned(albumMenu.albumId) ? sidebarLayout.unpinAlbum(albumMenu.albumId)
                                                                         : sidebarLayout.pinAlbum(albumMenu.albumId)
        }
        MenuSeparator {}
        MenuItem { text: qsTr("Edit Sidebar…"); onTriggered: editDialog.open() }
    }

    SidebarEditDialog {
        id: editDialog
        layout: sidebarLayout
        specs: sidebar.rowSpecs
        availableRow: id => sidebar.rowAvailable(id)
    }

    component SectionCaption: Item {
        id: caption
        property alias text: label.text
        property bool collapsible: false
        property bool open: true
        /// A caption within a group: lower, under a line.
        property bool minor: false
        signal toggled()
        Layout.fillWidth: true
        implicitHeight: (Theme.isWindows ? 40 : 34) - (minor ? 6 : 0)
        // d8-quality: a heading; a collapsible one is a button reachable by Tab, Space/Enter toggles it.
        activeFocusOnTab: collapsible
        Accessible.role: collapsible ? Accessible.Button : Accessible.Heading
        Accessible.name: text
        Accessible.description: collapsible ? (open ? qsTr("Expanded") : qsTr("Collapsed")) : ""
        Accessible.onPressAction: if (collapsible) toggled()
        Keys.onSpacePressed: if (collapsible) toggled()
        Keys.onReturnPressed: if (collapsible) toggled()
        Keys.onEnterPressed: if (collapsible) toggled()
        Rectangle {
            anchors.fill: parent
            anchors.leftMargin: Theme.spacingS
            anchors.rightMargin: Theme.spacingS
            radius: Theme.radius
            color: "transparent"
            border.width: caption.activeFocus && caption.collapsible ? 2 : 0
            border.color: Theme.accent
        }
        Rectangle {
            visible: caption.minor
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.leftMargin: Theme.isWindows ? 16 : 18
            anchors.rightMargin: Theme.spacingXxl
            y: 5
            height: 1
            color: Theme.separator
        }
        Label {
            id: label
            textFormat: Text.PlainText
            anchors.left: parent.left
            anchors.leftMargin: Theme.isWindows ? 16 : 18
            anchors.bottom: parent.bottom
            anchors.bottomMargin: Theme.spacingS
            font: Theme.captionFont
            color: Theme.secondaryText
        }
        Icon {
            visible: caption.collapsible
            iconId: caption.open ? "back" : "forward"
            rotation: caption.open ? -90 : 0
            Behavior on rotation { NumberAnimation { duration: Motion.fast; easing.type: Motion.enterEasing } } // d8-quality
            size: 12
            color: Theme.secondaryText
            anchors.right: parent.right
            anchors.rightMargin: Theme.spacingXxl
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
