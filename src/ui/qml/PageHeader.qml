// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

/// The header of a page, laid out the platform's way: a large title and a command bar on Windows 11, a header bar with
/// the title in the middle on GNOME, a toolbar with text beside icons on KDE, a unified toolbar on the Mac.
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
    /// delight-a: a wash of the cover's colour behind the header (SPEC §16.8); transparent for none.
    property color wash: "transparent"

    implicitHeight: Theme.headerHeight
    leftPadding: Theme.isWindows ? Theme.margin : 10
    rightPadding: Theme.isWindows ? 16 : 8

    background: Rectangle {
        color: Theme.isGnome ? Theme.palette.window : Theme.contentBackground
        Rectangle { // delight-a
            anchors.fill: parent
            color: header.wash
            Behavior on color { ColorAnimation { duration: 300 } }
        }
        Rectangle {
            visible: !Theme.isWindows
            anchors.bottom: parent.bottom
            width: parent.width
            height: 1
            color: Theme.separator
        }
    }

    RowLayout {
        anchors.fill: parent
        spacing: Theme.isWindows ? 4 : 6

        ToolButton {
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
                Layout.fillWidth: true
                text: header.title
                font: Theme.titleFont
                elide: Text.ElideRight
            }
            Label {
                Layout.fillWidth: true
                visible: header.subtitle.length > 0
                text: header.subtitle
                color: Theme.secondaryText
                font: Theme.smallFont
                elide: Text.ElideRight
            }
        }

        Item {
            visible: Theme.centeredTitle
            Layout.fillWidth: true
        }

        Row {
            id: trailing
            spacing: Theme.isWindows ? 2 : 4
            Layout.alignment: Qt.AlignVCenter
        }
    }

    // GNOME: the title stays in the middle of the header bar.
    ColumnLayout {
        visible: Theme.centeredTitle
        anchors.centerIn: parent
        spacing: 0
        width: Math.min(implicitWidth, header.width - 2 * (trailing.width + leadingRow.width + 60))
        Label {
            Layout.alignment: Qt.AlignHCenter
            Layout.maximumWidth: parent.width
            text: header.title
            font: Theme.titleFont
            elide: Text.ElideRight
        }
        Label {
            Layout.alignment: Qt.AlignHCenter
            Layout.maximumWidth: parent.width
            visible: header.subtitle.length > 0
            text: header.subtitle
            color: Theme.secondaryText
            font: Theme.smallFont
            elide: Text.ElideRight
        }
    }
}
