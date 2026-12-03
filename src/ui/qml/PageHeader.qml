// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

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
    readonly property bool inMainWindow: typeof window !== "undefined" && hostWindow === window
    /// The main window's sidebar is hidden: its header's parts (primary menu, start buttons) move here.
    readonly property bool sidebarHidden: inMainWindow && !window.sidebarVisible
    /// GNOME while the sidebar is hidden, KDE while the menu bar is hidden (as KDE apps show a hamburger menu then).
    readonly property bool showPrimaryMenu: !!App.session && ((Theme.isGnome && sidebarHidden)
                                                              || (Theme.isKde && inMainWindow && !window.menuBarShown))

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
            Behavior on color { ColorAnimation { duration: 300 } }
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

        ToolButton {
            id: backButton
            visible: header.showBack
            icon.name: Theme.iconName("back")
            icon.source: Theme.iconSource("back")
            display: AbstractButton.IconOnly
            onClicked: header.backClicked()
            ToolTip.visible: hovered
            ToolTip.delay: 600
            ToolTip.text: qsTr("Back")
        }

        Row {
            id: leadingRow
            spacing: 4
            Layout.alignment: Qt.AlignVCenter
        }

        ColumnLayout {
            visible: !Theme.centeredTitle
            spacing: 0
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignVCenter
            Label {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                text: header.title
                font: Theme.titleFont
                elide: Text.ElideRight
            }
            Label {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                visible: header.subtitle.length > 0
                text: header.subtitle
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
            spacing: Theme.isWindows ? 2 : Theme.isGnome ? 6 : 4
            Layout.alignment: Qt.AlignVCenter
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
            text: header.title
            font: Theme.titleFont
            elide: Text.ElideRight
        }
        Label {
            textFormat: Text.PlainText
            anchors.horizontalCenter: parent.horizontalCenter
            width: Math.min(implicitWidth, centeredTitle.available)
            horizontalAlignment: Text.AlignHCenter
            visible: header.subtitle.length > 0
            text: header.subtitle
            color: Theme.secondaryText
            font: Theme.smallFont
            elide: Text.ElideRight
        }
    }
}
