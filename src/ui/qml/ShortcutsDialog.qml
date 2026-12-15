// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

/// The keyboard shortcuts overview (GNOME's "Keyboard Shortcuts" window; Ctrl+? everywhere).
Dialog {
    id: dialog
    modal: true
    title: qsTr("Keyboard Shortcuts")
    standardButtons: Dialog.Close

    readonly property var groups: [
        //: Heading of a group of keyboard shortcuts
        { title: qsTr("General"), rows: [
            [qsTr("Search"), "Ctrl+F"], [qsTr("Settings"), "Ctrl+,"], [qsTr("Sync now"), "Ctrl+Shift+R"], [qsTr("Photo frame"), "F5"],
            [qsTr("Show or hide the sidebar"), "F9"], [qsTr("Full screen"), "F11"], [qsTr("Quit"), "Ctrl+Q"]] },
        { title: qsTr("Library"), rows: [
            [qsTr("Open"), "Enter"], [qsTr("Quick look"), "Space"], [qsTr("Select all"), "Ctrl+A"],
            [qsTr("Add to favourites"), "Ctrl+D"], [qsTr("Delete"), "Delete"], [qsTr("Zoom in / out"), "Ctrl++ / Ctrl+−"],
            [qsTr("New album"), "Ctrl+N"], [qsTr("Export"), "Ctrl+Shift+E"]] },
        { title: qsTr("Viewer"), rows: [
            [qsTr("Previous / next"), "← / →"], [qsTr("Zoom"), "+ / − / 0"], [qsTr("Info"), "I"], [qsTr("Filmstrip"), "T"], [qsTr("Back"), "Esc"]] }
    ]

    ScrollView {
        implicitWidth: 460
        implicitHeight: Math.min(520, content.implicitHeight)
        ColumnLayout {
            id: content
            width: 440
            spacing: 14
            Repeater {
                model: dialog.groups
                delegate: ColumnLayout {
                    id: columnDelegate
                    required property var modelData
                    Layout.fillWidth: true
                    spacing: Theme.spacingXs
                    Label { textFormat: Text.PlainText; text: columnDelegate.modelData.title; font: Theme.sectionFont }
                    Repeater {
                        model: columnDelegate.modelData.rows
                        delegate: RowLayout {
                            id: rowDelegate
                            required property var modelData
                            Layout.fillWidth: true
                            Label { textFormat: Text.PlainText; text: rowDelegate.modelData[0]; Layout.fillWidth: true }
                            Label {
                                textFormat: Text.PlainText
                                text: rowDelegate.modelData[1]
                                padding: 3
                                leftPadding: 7
                                rightPadding: 7
                                font: Theme.smallFont
                                background: Rectangle { radius: Theme.badgeRadius; color: Theme.placeholder; border.color: Theme.separator }
                            }
                        }
                    }
                }
            }
        }
    }
}
