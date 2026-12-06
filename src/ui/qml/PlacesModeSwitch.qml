// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// The segmented "Map | Grid" control of Places (Apple §19.1): shown when the server has places; the choice is
/// remembered (`places/mode`), and switching opens Places again in the other mode.
Rectangle {
    id: control

    /// The mode of the page that shows the control.
    property string mode: "map"

    visible: !!App.session && !!App.session.features.places
    implicitWidth: row.implicitWidth + 4
    implicitHeight: row.implicitHeight + 4
    radius: Theme.radius + 2
    color: Qt.rgba(Theme.text.r, Theme.text.g, Theme.text.b, 0.06)
    border.color: Theme.separator
    Accessible.role: Accessible.PageTabList
    Accessible.name: qsTr("View")

    Row {
        id: row
        anchors.centerIn: parent
        spacing: 2
        Repeater {
            model: [
                { mode: "map", text: qsTr("Map"), icon: "map" },
                { mode: "grid", text: qsTr("Grid"), icon: "grid" }
            ]
            delegate: ToolButton {
                required property var modelData
                text: modelData.text
                icon.name: Theme.iconName(modelData.icon)
                icon.source: Theme.iconSource(modelData.icon)
                icon.width: 16
                icon.height: 16
                display: AbstractButton.TextBesideIcon
                checkable: true
                checked: control.mode === modelData.mode
                focusPolicy: Qt.TabFocus
                implicitHeight: 28
                Accessible.role: Accessible.PageTab
                background: Rectangle {
                    radius: Theme.radius
                    color: parent.checked ? Theme.contentBackground : "transparent"
                    border.color: parent.checked ? Theme.separator : "transparent"
                }
                onClicked: {
                    if (modelData.mode === control.mode)
                        return
                    MapSettings.placesMode = modelData.mode
                    Navigator.navigate("places")
                }
            }
        }
    }
}
