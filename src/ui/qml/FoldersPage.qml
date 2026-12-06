// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// Utilities › Folders (Apple §7.11): the timeline folders as a folder browser. Subfolders come from a Depth-1 listing
/// (folders with a `.nomedia` marker and folders without photos are left out), the photos of a folder from the index;
/// a breadcrumb in the header leads back up.
Page {
    id: page

    /// The folder shown ("" lists the timeline folders when there are several).
    property string folderPath: ""
    property alias grid: gridView.grid

    background: Rectangle { color: Theme.contentBackground }

    FolderModel {
        id: folders
        session: App.session
        path: page.folderPath
    }
    MediaModel {
        id: media
        session: App.session
        source: "folder"
        // Nothing (no path has "//") until a folder is open.
        key: page.folderPath.length > 0 ? page.folderPath : "//"
    }

    readonly property var roots: folders.roots
    readonly property string root: {
        for (let i = 0; i < roots.length; ++i) {
            const r = roots[i]
            if (folderPath === r || r === "/" || folderPath.startsWith(r + "/"))
                return r
        }
        return ""
    }
    readonly property var crumbs: {
        const result = []
        if (roots.length > 1)
            result.push({ name: qsTr("Folders"), path: "" })
        if (root.length > 0) {
            result.push({ name: root === "/" ? qsTr("All files") : root.substring(root.lastIndexOf("/") + 1), path: root })
            const rest = folderPath.substring(root === "/" ? 1 : root.length + 1)
            let path = root === "/" ? "" : root
            const parts = rest.length > 0 ? rest.split("/") : []
            for (let i = 0; i < parts.length; ++i) {
                path += "/" + parts[i]
                result.push({ name: parts[i], path: path })
            }
        }
        return result
    }
    readonly property bool showsPhotos: folderPath.length > 0 && media.count > 0

    function open(path) {
        folderPath = path
        gridView.grid.clearSelection()
    }

    function goUp() {
        if (crumbs.length > 1)
            open(crumbs[crumbs.length - 2].path)
    }

    // One timeline folder: it is the top of the browser.
    onRootsChanged: if (folderPath.length === 0 && roots.length === 1) folderPath = roots[0]

    header: PageHeader {
        title: page.crumbs.length > 0 ? page.crumbs[page.crumbs.length - 1].name : qsTr("Folders")
        subtitle: {
            const parts = []
            if (folders.count > 0)
                parts.push(qsTr("%n folder(s)", "", folders.count))
            if (page.folderPath.length > 0 && media.loaded)
                parts.push(qsTr("%n item(s)", "", media.count))
            return parts.join(" · ")
        }
        showBack: page.crumbs.length > 1
        onBackClicked: page.goUp()

        // The breadcrumb: the folders above, each a button.
        leading: Row {
            spacing: 0
            visible: page.crumbs.length > 1
            Repeater {
                model: page.crumbs.slice(0, Math.max(0, page.crumbs.length - 1))
                delegate: Row {
                    id: rowDelegate
                    required property var modelData
                    spacing: 0
                    ToolButton {
                        text: rowDelegate.modelData.name
                        flat: true
                        font: Theme.smallFont
                        implicitHeight: 28
                        onClicked: page.open(rowDelegate.modelData.path)
                        Accessible.name: qsTr("Go to %1").arg(rowDelegate.modelData.name)
                    }
                    Label {
                        anchors.verticalCenter: parent.verticalCenter
                        text: "›"
                        color: Theme.secondaryText
                    }
                }
            }
        }

        HeaderButton {
            text: qsTr("Refresh")
            iconId: "refresh"
            onClicked: folders.reload()
        }
        HeaderButton {
            visible: page.showsPhotos
            text: qsTr("Zoom Out")
            iconId: "zoom-out"
            shortcut: "Ctrl+-"
            onClicked: gridView.grid.zoomOut()
        }
        HeaderButton {
            visible: page.showsPhotos
            text: qsTr("Zoom In")
            iconId: "zoom-in"
            shortcut: "Ctrl++"
            onClicked: gridView.grid.zoomIn()
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        Label {
            Layout.fillWidth: true
            Layout.margins: Theme.spacingM
            Layout.leftMargin: Theme.margin
            visible: folders.error.length > 0
            text: qsTr("Offline: showing the folders known on this computer.")
            color: Theme.secondaryText
            font: Theme.smallFont
        }

        // Subfolders: a strip above the photos, or the whole page when the folder has no photos of its own.
        ListView {
            id: strip
            Layout.fillWidth: true
            Layout.preferredHeight: 190
            Layout.topMargin: Theme.spacingXl
            visible: page.showsPhotos && folders.count > 0
            orientation: ListView.Horizontal
            spacing: Theme.spacingXs
            leftMargin: Theme.margin - 6
            rightMargin: Theme.margin - 6
            clip: true
            model: page.showsPhotos ? folders : null
            ScrollBar.horizontal: ScrollBar {}
            delegate: FolderCard {
                width: 150
                height: 180
            }
        }
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: 1
            visible: strip.visible
            color: Theme.separator
        }

        GridView {
            id: folderGrid
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: Theme.margin
            Layout.rightMargin: Theme.margin - 12
            visible: !page.showsPhotos
            clip: true
            model: page.showsPhotos ? null : folders
            readonly property int columns: Math.max(2, Math.floor(width / 190))
            cellWidth: Math.floor(width / columns)
            cellHeight: cellWidth + 56
            keyNavigationEnabled: true
            ScrollBar.vertical: ScrollBar {}
            delegate: FolderCard {
                width: folderGrid.cellWidth - 12
                height: folderGrid.cellHeight - 12
            }
        }

        PhotoGridView {
            id: gridView
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: page.showsPhotos
            model: media
        }
    }

    ColumnLayout {
        anchors.centerIn: parent
        width: Math.min(parent.width - 48, 420)
        visible: !folders.loading && folders.count === 0 && !page.showsPhotos && (media.loaded || page.folderPath.length === 0)
        spacing: Theme.spacingL
        Icon {
            Layout.alignment: Qt.AlignHCenter
            iconId: "folder"
            size: 56
            color: Theme.tertiaryText
        }
        Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            text: qsTr("No photos in this folder")
            font: Theme.titleFont
            wrapMode: Text.Wrap
        }
    }
    BusyIndicator {
        anchors.centerIn: parent
        running: folders.loading && folders.count === 0 && !page.showsPhotos
        visible: running
    }

    component FolderCard: AlbumCard {
        required property string path
        required property string name
        required property int itemCount
        required property var cover
        required property string coverEtag
        cardTitle: name
        cardSubtitle: qsTr("%n item(s)", "", itemCount)
        coverFileId: cover
        coverEtagValue: coverEtag
        placeholderIcon: "folder"
        onOpened: page.open(path)
    }

    // Back to the folder above with Alt+Left / ⌘[, as file managers do.
    Shortcut {
        sequences: [StandardKey.Back]
        enabled: page.crumbs.length > 1 && !AppWindow.viewerActive
        onActivated: page.goUp()
    }
}
