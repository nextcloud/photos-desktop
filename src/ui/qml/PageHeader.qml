// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// The header of a page, laid out the platform's way: a large title and a command bar on Windows 11, a header bar with
/// the title in the middle on GNOME, a toolbar with text beside icons on KDE, a unified toolbar on the Mac.
/// linux-polish: on GNOME it is the window's header bar (client-side decorations): it moves and maximises the window
/// and carries the window buttons and, while the sidebar is hidden, the primary menu.
ToolBar {
    id: header

    property string title
    property string subtitle
    property bool showBack: false
    signal backClicked()
    /// Buttons on the trailing side (HeaderButton items).
    default property alias actions: trailing.data
    /// Items before the title (filter menus).
    property alias leading: leadingRow.data
    /// delight-a: a wash of the cover's colour behind the header (Apple §16.8); transparent for none.
    property color wash: "transparent"

    // linux-polish: the header bar's parts that belong to the window, not to the page.
    readonly property var hostWindow: Window.window
    readonly property bool csd: Csd.enabled && !!hostWindow && (hostWindow.flags & Qt.FramelessWindowHint) !== 0
    readonly property bool inMainWindow: !!hostWindow && hostWindow === AppWindow.window
    /// The sidebar left the window's row for a narrow window (MainView): it opens over the page.
    readonly property bool sidebarCollapsed: inMainWindow && !!AppWindow.mainView && AppWindow.mainView.sidebarCollapsed
    /// The main window's sidebar is hidden: its header's parts (primary menu, start buttons) move here.
    readonly property bool sidebarHidden: inMainWindow && (!AppWindow.sidebarVisible || (sidebarCollapsed && !Theme.isWindows))

    /// The grid of the page this is the header of, while it is the page in front.
    readonly property var pageGrid: inMainWindow && parent && parent.grid && parent.grid === AppWindow.activeGrid ? parent.grid : null
    /// Photos are selected on the page: the header says how many and carries the commands for them.
    readonly property bool selecting: !!pageGrid && AppWindow.selection.count > 0
    readonly property string shownTitle: selecting ? qsTr("%n selected", "", AppWindow.selection.count) : title
    readonly property string shownSubtitle: selecting ? "" : subtitle

    /// Windows and KDE label the buttons of a header (text beside the icon) — all of them while they fit beside the
    /// title, none when they do not, so a header never shows a mix (HeaderButton.qml).
    function labelsWidth(row) {
        let total = 0
        for (let i = 0; i < row.children.length; ++i) {
            const child = row.children[i]
            if (child.visible && child.labelWidth !== undefined)
                total += child.labelWidth + row.spacing
        }
        return total
    }
    readonly property real buttonRoom: availableWidth - Math.min(titleLabel.implicitWidth, 260) - 24
                                       - (backButton.visible ? backButton.width + 6 : 0)
                                       - (sidebarButton.visible ? sidebarButton.width + 6 : 0)
                                       - (clearButton.visible ? clearButton.width + 6 : 0)
                                       - (leadingRow.visible ? leadingRow.width + 6 : 0)
                                       - (primaryMenuButton.visible ? primaryMenuButton.width + 6 : 0)
    readonly property bool labelsFit: (Theme.isWindows || Theme.isKde)
                                      && labelsWidth(selecting && selectionLoader.item ? selectionLoader.item : trailing) <= buttonRoom

    // Escape while the keyboard is in the header ends the selection, as it does in the grid.
    Keys.onEscapePressed: event => {
        if (selecting) {
            Commands.all.deselectAll.trigger()
            pageGrid.forceActiveFocus()
        } else {
            event.accepted = false
        }
    }
    /// GNOME while the sidebar is hidden, KDE while the menu bar is hidden (as KDE apps show a hamburger menu then).
    readonly property bool showPrimaryMenu: !!App.session && ((Theme.isGnome && sidebarHidden)
                                                              || (Theme.isKde && inMainWindow && !AppWindow.menuBarShown))

    implicitHeight: Theme.headerHeight
    leftPadding: Theme.isWindows ? Theme.margin : Theme.isGnome ? 6 : 10
    rightPadding: Theme.isWindows ? 16 : Theme.isGnome ? 6 : 8

    /// linux-polish: the rounded top corners of a frameless GNOME window, when this is an ApplicationWindow's `header`.
    property real cornerRadius: 0

    background: Rectangle {
        color: Theme.isGnome ? Theme.headerBarBackground : Theme.contentBackground
        topLeftRadius: header.cornerRadius
        topRightRadius: header.cornerRadius
        Rectangle { // delight-a
            anchors.fill: parent
            color: header.wash
            topLeftRadius: header.cornerRadius
            topRightRadius: header.cornerRadius
            Behavior on color { ColorAnimation { duration: Motion.fade } }
        }
        Rectangle {
            visible: !Theme.isWindows
            anchors.bottom: parent.bottom
            width: parent.width
            height: 1
            color: Theme.separator
        }
        // GNOME: drag to move, double-click to maximise (where no button takes the click).
        CsdDragArea {
            anchors.fill: parent
        }
    }

    RowLayout {
        anchors.fill: parent
        spacing: Theme.isWindows ? 4 : 6

        CsdWindowControls {
            id: startControls
            visible: header.csd && (!header.inMainWindow || header.sidebarHidden) && buttons.length > 0
            buttons: Csd.startButtons
            Layout.alignment: Qt.AlignVCenter
        }

        // A narrow window: the sidebar opens over the page (Windows keeps a rail with this button instead).
        HeaderButton {
            id: sidebarButton
            visible: header.sidebarCollapsed && !Theme.isWindows
            text: qsTr("Show Sidebar")
            iconId: "sidebar"
            shortcut: header.inMainWindow ? Commands.all.toggleSidebar.shortcut : undefined
            onClicked: Commands.all.toggleSidebar.trigger()
        }

        HeaderButton {
            id: backButton
            visible: header.showBack && !header.selecting
            //: Button: goes back to the page before
            text: qsTr("Back")
            iconId: "back"
            onClicked: header.backClicked()
        }

        HeaderButton {
            id: clearButton
            visible: header.selecting
            text: qsTr("Clear Selection")
            iconId: "close"
            shortcut: "Esc"
            onClicked: Commands.all.deselectAll.trigger()
        }

        Row {
            id: leadingRow
            visible: !header.selecting
            spacing: Theme.spacingXs
            Layout.alignment: Qt.AlignVCenter
        }

        ColumnLayout {
            visible: !Theme.centeredTitle
            spacing: 0
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignVCenter
            Label {
                id: titleLabel
                textFormat: Text.PlainText
                Layout.fillWidth: true
                text: header.shownTitle
                font: Theme.titleFont
                elide: Text.ElideRight
            }
            Label {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                visible: header.shownSubtitle.length > 0
                text: header.shownSubtitle
                color: Theme.secondaryText
                font: Theme.smallFont
                elide: Text.ElideRight
            }
        }

        Item {
            id: centerSpace
            visible: Theme.centeredTitle
            Layout.fillWidth: true
            Layout.fillHeight: true
        }

        Row {
            id: trailing
            /// Read by the HeaderButtons in the row.
            readonly property bool showLabels: header.labelsFit
            visible: !header.selecting
            spacing: Theme.isWindows ? 2 : Theme.isGnome ? 6 : 4
            Layout.alignment: Qt.AlignVCenter
        }

        // The selection's commands in place of the page's (Main.qml's actions; the menus are the grid's own).
        Loader {
            id: selectionLoader
            active: header.selecting // only ever in the main window: its commands are not there in the others
            visible: active
            Layout.alignment: Qt.AlignVCenter
            sourceComponent: Component {
                Row {
                    id: selectionRow
                    readonly property bool showLabels: header.labelsFit
                    readonly property var view: header.pageGrid ? header.pageGrid.gridView : null
                    spacing: trailing.spacing
                    Accessible.role: Accessible.ToolBar
                    //: Name of the toolbar with the commands for the selected photos
                    Accessible.name: qsTr("Selection")
                    HeaderButton {
                        text: Commands.all.favorite.text
                        iconId: AppWindow.selection.allFavorite ? "favorite-filled" : "favorite"
                        shortcut: Commands.all.favorite.shortcut
                        enabled: Commands.all.favorite.enabled
                        onClicked: Commands.all.favorite.trigger()
                    }
                    HeaderButton {
                        id: albumButton
                        text: qsTr("Add to Album")
                        iconId: "album"
                        visible: !!App.session && !!App.session.features.photosDAV
                        onClicked: selectionRow.view.openAlbumMenu(albumButton)
                    }
                    HeaderButton {
                        // Sharing a photo is its link (albums are shared from their page).
                        text: qsTr("Copy Link")
                        iconId: "link"
                        enabled: AppWindow.selection.count === 1
                        onClicked: {
                            selectionRow.view.copySelectionLink()
                            Notifier.showMessage(qsTr("The link is on the clipboard."))
                        }
                    }
                    HeaderButton {
                        text: Commands.all.exportSelection.text
                        iconId: "download"
                        shortcut: Commands.all.exportSelection.shortcut
                        enabled: Commands.all.exportSelection.enabled
                        onClicked: Commands.all.exportSelection.trigger()
                    }
                    HeaderButton {
                        text: Commands.all.remove.text
                        iconId: "trash"
                        enabled: Commands.all.remove.enabled
                        onClicked: Commands.all.remove.trigger()
                    }
                    HeaderButton {
                        id: moreButton
                        text: qsTr("More Actions")
                        iconId: "more"
                        onClicked: selectionRow.view.openSelectionMenu(moreButton)
                    }
                }
            }
        }

        // GNOME: the primary menu, here while the sidebar (its usual place) is hidden; KDE: while the menu bar is.
        HeaderButton {
            id: primaryMenuButton
            visible: header.showPrimaryMenu
            text: qsTr("Main Menu")
            iconId: "menu"
            onClicked: primaryMenuLoader.item.popup(this, width - primaryMenuLoader.item.width, height)
            Loader {
                id: primaryMenuLoader
                active: header.showPrimaryMenu
                sourceComponent: PrimaryMenu {}
            }
        }

        CsdWindowControls {
            id: endControls
            visible: header.csd && buttons.length > 0
            buttons: Csd.endButtons
            Layout.alignment: Qt.AlignVCenter
        }
    }

    // GNOME: the title stays in the middle of the header bar, as wide as the space between the two sides allows.
    Column {
        id: centeredTitle
        visible: Theme.centeredTitle
        anchors.centerIn: parent
        spacing: 0
        // The narrower side decides: the title is centred on the bar, not on the space left between the sides.
        readonly property real available: Math.max(0, header.availableWidth
                                                   - 2 * Math.max(centerSpace.x, header.availableWidth - centerSpace.x - centerSpace.width)
                                                   - 12)
        Label {
            textFormat: Text.PlainText
            anchors.horizontalCenter: parent.horizontalCenter
            width: Math.min(implicitWidth, centeredTitle.available)
            horizontalAlignment: Text.AlignHCenter
            text: header.shownTitle
            font: Theme.titleFont
            elide: Text.ElideRight
        }
        Label {
            textFormat: Text.PlainText
            anchors.horizontalCenter: parent.horizontalCenter
            width: Math.min(implicitWidth, centeredTitle.available)
            horizontalAlignment: Text.AlignHCenter
            visible: header.shownSubtitle.length > 0
            text: header.shownSubtitle
            color: Theme.secondaryText
            font: Theme.smallFont
            elide: Text.ElideRight
        }
    }
}
