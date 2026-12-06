// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos

/// The Remove tool (SPEC §7.15, Apple §21.5, EDIT-FORMAT §4.9): paint over an object on the photo; the painted area is
/// stored in the edit and filled in from its surroundings. Every stroke is one undo step.
ColumnLayout {
    id: panel

    required property var model
    /// The brush's radius as a fraction of the photo's shorter side.
    property real radius: 0.03

    spacing: Theme.spacingL
    Item { implicitHeight: 2 }
    Label {
        Layout.leftMargin: Theme.margin
        Layout.rightMargin: Theme.margin
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        text: qsTr("Paint over what you want to remove. It is filled in from what is around it.")
    }
    RowLayout {
        Layout.leftMargin: Theme.margin
        Layout.rightMargin: Theme.margin
        Label { text: qsTr("Brush Size") }
        Slider {
            Layout.fillWidth: true
            from: 0.008
            to: 0.12
            value: panel.radius
            onMoved: panel.radius = value
            Accessible.name: qsTr("Brush Size")
        }
    }
    Label {
        Layout.leftMargin: Theme.margin
        text: qsTr("%n object(s) removed", "", panel.model.removalCount)
        color: Theme.secondaryText
        font: Theme.smallFont
    }
    Button {
        Layout.leftMargin: Theme.margin
        text: qsTr("Clear All")
        enabled: panel.model.removalCount > 0
        onClicked: panel.model.clearRemovals()
    }
    Label {
        Layout.leftMargin: Theme.margin
        Layout.rightMargin: Theme.margin
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        font: Theme.smallFont
        color: Theme.secondaryText
        text: qsTr("Apps that do not know removed objects show the original until you apply the edits to the file.")
    }
    Item { Layout.fillHeight: true }
}
