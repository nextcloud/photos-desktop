// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// The transfers view (Apple §7.17 "progress in the toolbar and in a transfers view"): every upload with its progress,
/// cancel and retry; "Retry All", "Cancel All" and "Clear" for the list.
Popup {
    id: popup

    width: 400
    height: Math.min(520, column.implicitHeight + topPadding + bottomPadding)
    padding: 0
    topPadding: 12
    bottomPadding: 8
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    readonly property color errorColor: Theme.isWindows ? "#c42b1c" : "#e01b24"
    readonly property color successColor: Theme.dark ? "#57e389" : "#26a269"

    background: Rectangle {
        color: Theme.palette.window
        radius: Theme.cardRadius
        border.color: Theme.separator
    }

    contentItem: ColumnLayout {
        id: column
        spacing: 8

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 10
            spacing: 6
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 0
                Label {
                    text: qsTr("Uploads")
                    font: Theme.sectionFont
                }
                Label {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    visible: text.length > 0
                    text: Uploads.summary
                    color: Uploads.failedCount > 0 && !Uploads.running ? popup.errorColor : Theme.secondaryText
                    font: Theme.smallFont
                    elide: Text.ElideRight
                }
            }
            Button {
                visible: Uploads.failedCount > 0
                text: qsTr("Retry All")
                flat: true
                onClicked: Uploads.retryFailed()
            }
            Button {
                visible: Uploads.running
                text: qsTr("Cancel All")
                flat: true
                onClicked: Uploads.cancelAll()
            }
            Button {
                visible: !Uploads.running && Uploads.count > 0
                text: qsTr("Clear")
                flat: true
                onClicked: Uploads.clearFinished()
            }
        }

        ProgressBar {
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            visible: Uploads.running
            value: Uploads.fraction
        }

        Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Theme.separator }

        ListView {
            id: list
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(contentHeight, 400)
            clip: true
            model: Uploads
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            delegate: ItemDelegate {
                id: row
                required property int index
                required property string name
                required property string localPath
                required property string folder
                required property int status
                required property real progress
                required property real size
                required property string error
                required property string albumTitle
                required property bool isVideo

                width: ListView.view.width
                height: 56
                hoverEnabled: true
                background: Rectangle {
                    color: row.hovered ? Qt.rgba(Theme.text.r, Theme.text.g, Theme.text.b, 0.05) : "transparent"
                }
                contentItem: RowLayout {
                    spacing: 10
                    Item {
                        Layout.leftMargin: 4
                        implicitWidth: 40
                        implicitHeight: 40
                        Rectangle {
                            anchors.fill: parent
                            radius: Theme.radius
                            color: Theme.placeholder
                        }
                        Image {
                            anchors.fill: parent
                            visible: !row.isVideo
                            source: row.isVideo ? "" : "image://local/" + encodeURIComponent(row.localPath) + "?max=96"
                            sourceSize: Qt.size(80, 80)
                            fillMode: Image.PreserveAspectCrop
                            asynchronous: true
                            clip: true
                        }
                        Icon {
                            anchors.centerIn: parent
                            visible: row.isVideo
                            iconId: "video"
                            size: 18
                            color: Theme.secondaryText
                        }
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 3
                        Label {
                            textFormat: Text.PlainText
                            Layout.fillWidth: true
                            text: row.name
                            elide: Text.ElideMiddle
                        }
                        ProgressBar {
                            Layout.fillWidth: true
                            visible: row.status === Uploads.Uploading
                            value: row.progress
                        }
                        Label {
                            textFormat: Text.PlainText
                            Layout.fillWidth: true
                            visible: row.status !== Uploads.Uploading || row.size > 0
                            elide: Text.ElideRight
                            font: Theme.smallFont
                            color: row.status === Uploads.Failed ? popup.errorColor : Theme.secondaryText
                            text: {
                                switch (row.status) {
                                case Uploads.Waiting: return qsTr("Waiting")
                                case Uploads.Uploading:
                                    if (row.progress <= 0)
                                        return qsTr("Preparing…")
                                    return qsTr("%1 of %2").arg(App.formatBytes(row.progress * row.size)).arg(App.formatBytes(row.size))
                                case Uploads.Done:
                                    return row.albumTitle.length > 0 ? qsTr("Uploaded and added to “%1”").arg(row.albumTitle)
                                                                     : qsTr("Uploaded to %1").arg(row.folder)
                                case Uploads.Failed: return row.error
                                case Uploads.Cancelled: return qsTr("Cancelled")
                                }
                                return ""
                            }
                        }
                    }
                    Icon {
                        visible: row.status === Uploads.Done
                        iconId: "check"
                        size: 16
                        color: popup.successColor
                        Layout.rightMargin: 10
                    }
                    ToolButton {
                        visible: row.status === Uploads.Waiting || row.status === Uploads.Uploading
                        icon.name: Theme.iconName("close")
                        icon.source: Theme.iconSource("close")
                        display: AbstractButton.IconOnly
                        text: qsTr("Cancel Upload")
                        ToolTip.visible: hovered || visualFocus
                        ToolTip.delay: 600
                        ToolTip.text: text
                        onClicked: Uploads.cancel(row.index)
                    }
                    ToolButton {
                        visible: row.status === Uploads.Failed || row.status === Uploads.Cancelled
                        icon.name: Theme.iconName("refresh")
                        icon.source: Theme.iconSource("refresh")
                        display: AbstractButton.IconOnly
                        text: qsTr("Try Again")
                        ToolTip.visible: hovered || visualFocus
                        ToolTip.delay: 600
                        ToolTip.text: text
                        onClicked: Uploads.retry(row.index)
                    }
                }
            }
        }

        Label {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            Layout.margins: 16
            visible: Uploads.count === 0
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            color: Theme.secondaryText
            text: qsTr("No uploads. Drop photos on the window, or use Upload Photos… (%1).")
                  .arg(Theme.isMac ? "⌘U" : qsTr("Ctrl+U"))
        }
    }
}
