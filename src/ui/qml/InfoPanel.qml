// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// The info panel (Apple §7.4): date, place, file, size, dimensions, owner, caption.
Pane {
    id: panel
    property var details: ({})
    signal closeRequested()

    padding: Theme.margin
    background: Rectangle {
        color: Theme.palette.window
        Rectangle { width: 1; height: parent.height; color: Theme.separator }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 14

        RowLayout {
            Layout.fillWidth: true
            Label {
                Layout.fillWidth: true
                text: qsTr("Info")
                font: Theme.titleFont
            }
            ToolButton {
                icon.name: Theme.iconName("close")
                icon.source: Theme.iconSource("close")
                display: AbstractButton.IconOnly
                text: qsTr("Close") // d8-quality: the name screen readers say
                onClicked: panel.closeRequested()
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Close")
            }
        }

        Label {
            Layout.fillWidth: true
            visible: (panel.details.caption || "").length > 0
            text: panel.details.caption || ""
            wrapMode: Text.Wrap
            font.italic: true
        }

        InfoRow {
            iconId: "memories"
            title: panel.details.timestamp ? App.formatDate(panel.details.timestamp, true) : ""
            subtitle: panel.details.capturedAt ? "" : qsTr("Date of the file (no capture date)")
        }
        InfoRow {
            iconId: "place"
            visible: (panel.details.place || "").length > 0 || panel.details.latitude !== undefined
            title: panel.details.place || qsTr("Location")
            subtitle: panel.details.latitude !== undefined
                      ? panel.details.latitude.toFixed(5) + ", " + panel.details.longitude.toFixed(5) : ""
            link: panel.details.latitude !== undefined
                  ? "https://www.openstreetmap.org/?mlat=" + panel.details.latitude + "&mlon=" + panel.details.longitude + "#map=15/" + panel.details.latitude + "/" + panel.details.longitude
                  : ""
        }
        InfoRow {
            iconId: panel.details.isVideo ? "video" : "photo"
            title: panel.details.name || ""
            subtitle: {
                const parts = []
                if (panel.details.width && panel.details.height)
                    parts.push(panel.details.width + " × " + panel.details.height)
                if (panel.details.size)
                    parts.push(App.formatBytes(panel.details.size))
                if (panel.details.duration)
                    parts.push(App.formatDuration(panel.details.duration))
                return parts.join(" · ")
            }
        }
        InfoRow {
            iconId: "folder"
            title: panel.details.directory || ""
            visible: (panel.details.directory || "").length > 0 && panel.details.isOwn
        }
        InfoRow {
            iconId: "shared"
            visible: !panel.details.isOwn && (panel.details.ownerDisplayName || panel.details.ownerId || "").length > 0
            title: qsTr("Shared by %1").arg(panel.details.ownerDisplayName || panel.details.ownerId || "")
        }
        Item { Layout.fillHeight: true }
    }

    component InfoRow: RowLayout {
        property string iconId
        property string title
        property string subtitle
        property string link
        Layout.fillWidth: true
        spacing: 12
        visible: title.length > 0
        Icon {
            Layout.alignment: Qt.AlignTop
            iconId: parent.iconId
            size: 18
            color: Theme.secondaryText
        }
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 2
            Label {
                Layout.fillWidth: true
                text: parent.parent.title
                wrapMode: Text.WrapAnywhere
                color: parent.parent.link.length > 0 ? Theme.accent : Theme.text
                MouseArea {
                    anchors.fill: parent
                    enabled: parent.parent.parent.link.length > 0
                    cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                    onClicked: Qt.openUrlExternally(parent.parent.parent.link)
                }
            }
            Label {
                Layout.fillWidth: true
                visible: text.length > 0
                text: parent.parent.subtitle
                color: Theme.secondaryText
                font: Theme.smallFont
                wrapMode: Text.Wrap
            }
        }
    }
}
