// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// memory-perf: Settings › Storage › Smart offline (SPEC §7.19, Apple §15.8.1): photos kept on this computer by
/// themselves — recent ones, favourites, the coming days' memories, albums opened lately — within the space chosen.
ColumnLayout {
    id: section
    property alias model: smart

    Layout.fillWidth: true
    spacing: Theme.spacingL

    SmartOfflineModel {
        id: smart
        session: App.session
    }

    Label {
        Layout.topMargin: Theme.spacingM
        text: qsTr("Smart offline")
        font: Theme.sectionFont
        Accessible.role: Accessible.Heading
    }
    Label {
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        text: qsTr("Keeps the photos you most likely want without a connection on this computer: recent ones, favorites, the coming days' memories and albums you opened lately. Downloads only on connections that are not metered.")
    }
    RowLayout {
        spacing: Theme.spacingL
        Label {
            id: spaceLabel
            text: qsTr("Space to use:")
        }
        ComboBox {
            id: budgetBox
            Accessible.name: spaceLabel.text
            textRole: "text"
            valueRole: "value"
            model: [
                { value: "off", text: qsTr("Off") },
                { value: "small", text: qsTr("Small (1 GB)") },
                { value: "medium", text: qsTr("Medium (5 GB)") },
                { value: "large", text: qsTr("Large (20 GB)") }
            ]
            Component.onCompleted: currentIndex = indexOfValue(smart.budget)
            onActivated: smart.budget = currentValue
            Connections {
                target: smart
                function onChanged() { budgetBox.currentIndex = budgetBox.indexOfValue(smart.budget) }
            }
        }
    }
    CheckBox {
        text: qsTr("Keep originals")
        enabled: smart.budget !== "off"
        checked: smart.keepOriginals
        onToggled: smart.keepOriginals = checked
    }
    Label {
        Layout.fillWidth: true
        Layout.topMargin: -8
        Layout.leftMargin: 28
        wrapMode: Text.Wrap
        color: Theme.secondaryText
        font: Theme.smallFont
        text: qsTr("When off, photos are kept as previews of 2048 pixels, which fill a screen. Videos are always kept as previews.")
    }
    Label {
        textFormat: Text.PlainText
        Layout.fillWidth: true
        visible: smart.budget !== "off"
        wrapMode: Text.Wrap
        text: smart.usageText
    }
    Label {
        textFormat: Text.PlainText
        Layout.fillWidth: true
        visible: smart.budget !== "off" && text.length > 0
        wrapMode: Text.Wrap
        color: Theme.secondaryText
        font: Theme.smallFont
        text: smart.coverageText
    }
    Label {
        textFormat: Text.PlainText
        Layout.fillWidth: true
        visible: text.length > 0
        wrapMode: Text.Wrap
        color: Theme.secondaryText
        font: Theme.smallFont
        text: smart.statusText
    }
    Button {
        visible: smart.budget !== "off"
        text: qsTr("Update Now")
        onClicked: smart.updateNow()
    }
}
