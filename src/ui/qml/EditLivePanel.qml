// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos

/// The Live tool (SPEC §7.15, EDIT-FORMAT §3.2 `live`): the Live Photo as it is, its motion looping or bouncing, or a
/// long exposure made from the motion (its frames averaged, as a camera with a long shutter would see it).
ColumnLayout {
    id: panel

    required property var model

    spacing: Theme.spacingS
    Item { implicitHeight: 2 }
    ButtonGroup { id: effects }
    Repeater {
        model: [
            { effect: "live", title: qsTr("Live"), detail: qsTr("The photo with its motion, as taken.") },
            { effect: "loop", title: qsTr("Loop"), detail: qsTr("The motion plays over and over.") },
            { effect: "bounce", title: qsTr("Bounce"), detail: qsTr("The motion plays forwards and back.") },
            { effect: "longExposure", title: qsTr("Long Exposure"), detail: qsTr("Moving water and lights blur, as with a slow shutter.") }
        ]
        ColumnLayout {
            id: columnDelegate
            required property var modelData
            Layout.leftMargin: Theme.margin
            Layout.rightMargin: Theme.margin
            spacing: 0
            RadioButton {
                text: columnDelegate.modelData.title
                ButtonGroup.group: effects
                checked: panel.model.liveEffect === columnDelegate.modelData.effect
                onClicked: panel.model.liveEffect = columnDelegate.modelData.effect
            }
            Label {
                textFormat: Text.PlainText
                Layout.leftMargin: 28
                Layout.fillWidth: true
                text: columnDelegate.modelData.detail
                wrapMode: Text.Wrap
                font: Theme.smallFont
                color: Theme.secondaryText
            }
        }
    }
    ProgressBar {
        Layout.leftMargin: Theme.margin
        Layout.rightMargin: Theme.margin
        Layout.fillWidth: true
        visible: panel.model.liveProgress > 0
        value: panel.model.liveProgress
    }
    Label {
        Layout.leftMargin: Theme.margin
        visible: panel.model.liveProgress > 0
        text: qsTr("Making the long exposure…")
        font: Theme.smallFont
        color: Theme.secondaryText
    }
    Item { Layout.fillHeight: true }
}
