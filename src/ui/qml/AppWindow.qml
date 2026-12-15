// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma Singleton
import QtCore
import QtQuick
import QtQuick.Controls
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// What a page or a dialog may know about the main window: the grid in front and its selection, whether the viewer or
/// the editor is open, the view options, and the window-wide services (culling, organising, uploads). The main window
/// (AppWindowParts.qml) and the pages write these; no QML file reaches into Main.qml.
QtObject {
    id: app

    /// The main window (null in a test without one).
    property ApplicationWindow window
    readonly property bool fullScreen: !!window && window.visibility === Window.FullScreen
    /// The window's content (Main.qml sets it): the pages and what lies over them.
    property Overlays overlays
    /// The page area with the sidebar, while an account is shown.
    readonly property MainView mainView: overlays ? overlays.mainView : null

    /// The grid of the page in front (commands act on its selection); the pages set it.
    property PhotoGrid activeGrid
    readonly property SelectionState selection: SelectionState {
        grid: app.activeGrid
        viewerActive: app.viewerActive
        viewer: app.viewer
        editorActive: app.editorActive
        editorFileId: app.editorFileId
    }

    // The viewer, the editor and a film lie over the pages.
    readonly property bool viewerActive: !!overlays && overlays.viewerActive
    /// The open viewer (Viewer.qml) and editor (Editor.qml), or null.
    readonly property var viewer: overlays ? overlays.viewerItem : null
    readonly property bool editorActive: !!overlays && overlays.editorActive
    readonly property var editorFileId: overlays ? overlays.editorFileId : 0
    readonly property var editor: overlays ? overlays.editorItem : null
    readonly property bool filmActive: !!overlays && overlays.filmActive

    // View options.
    property bool infoVisible: false
    property bool sidebarVisible: true
    property bool squareTiles: true
    property int zoomLevel: 3
    /// linux-polish: KDE apps can hide their menu bar (Ctrl+M), remembered across starts.
    property bool showMenuBar: true
    readonly property bool menuBarShown: Theme.usesMenuBar && !!App.session && (!Theme.isKde || showMenuBar)
    readonly property Settings windowSettings: Settings {
        category: "window"
        property alias showMenuBar: app.showMenuBar
    }

    // Window-wide services (one instance each, in the main window).
    readonly property CullServices cull: overlays ? overlays.cull : null
    readonly property OrganizeServices organize: overlays ? overlays.organize : null
    readonly property UploadController uploadController: overlays ? overlays.uploadController : null
}
