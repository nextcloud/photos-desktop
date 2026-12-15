// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// The Backup page (SPEC §7.17.5, Apple §7.18.7): state, progress and the current file, the first-run summary, what is
/// not backed up yet (local thumbnails), and the lists of failed, online-only and desktop-client files; connected
/// devices to import from.
Page {
    id: page

    property var grid: null
    property bool showDetails: false
    // Before the first run the card's Start Backup is the one button that starts it; pausing means nothing yet.
    readonly property bool settled: Backup.enabled && !Backup.awaitingConfirmation && Backup.phase !== "otherAccount"

    background: Rectangle { color: Theme.contentBackground }

    header: PageHeader {
        title: qsTr("Backup")
        // The state is the first line of the card below; the header does not say it again.

        HeaderButton {
            text: qsTr("Back Up Now")
            iconId: "upload"
            primary: true
            visible: page.settled
            enabled: Backup.enabled && Backup.accountShown && !Backup.running
            onClicked: Backup.backUpNow()
        }
        HeaderButton {
            text: Backup.userPaused ? qsTr("Resume") : qsTr("Pause")
            iconId: Backup.userPaused ? "play" : "pause"
            visible: page.settled || Backup.userPaused
            onClicked: Backup.userPaused ? Backup.resume() : pauseMenu.popup(this, 0, height)
            Menu {
                id: pauseMenu
                MenuItem { text: qsTr("Pause for 1 Hour"); onTriggered: Backup.pauseFor(60) }
                MenuItem { text: qsTr("Pause Until Tomorrow"); onTriggered: Backup.pauseUntilTomorrow() }
            }
        }
        // capture: free up space (SPEC-2026-11-27 §8.1.6)
        HeaderButton {
            text: qsTr("Free Up Space…")
            iconId: "free-up"
            visible: Backup.enabled && Backup.canFreeUp
            enabled: !Backup.freeUpBusy
            onClicked: AppWindow.uploadController.showFreeUp()
        }
        HeaderButton {
            text: qsTr("Backup Settings")
            iconId: "settings"
            onClicked: Navigator.openSettingsPage("backup")
        }
        HeaderButton {
            visible: Theme.isWindows // linux-polish: GNOME's primary menu is in the sidebar's header bar
            text: Theme.isGnome ? qsTr("Main Menu") : qsTr("More")
            iconId: Theme.isGnome ? "menu" : "more"
            onClicked: primaryMenu.popup(this, width - primaryMenu.width, height)
            PrimaryMenu { id: primaryMenu }
        }
    }

    ScrollView {
        id: scroller
        anchors.fill: parent
        contentWidth: availableWidth

        ColumnLayout {
            width: scroller.availableWidth
            spacing: 20

            Item { implicitHeight: 4 }

            // Off: what backup does, and the way to set it up.
            ColumnLayout {
                visible: !Backup.enabled
                // Centred as a block: filling the width, its centred items sat left of the page's middle.
                Layout.alignment: Qt.AlignHCenter
                Layout.maximumWidth: 560
                Layout.topMargin: 48
                Layout.leftMargin: Theme.margin
                Layout.rightMargin: Theme.margin
                spacing: Theme.spacingXl
                Icon {
                    Layout.alignment: Qt.AlignHCenter
                    iconId: "upload"
                    size: 48
                    color: Theme.secondaryText
                }
                Label {
                    Layout.alignment: Qt.AlignHCenter
                    text: qsTr("Back up the photos on this computer")
                    font: Theme.headingFont
                }
                Label {
                    Layout.alignment: Qt.AlignHCenter
                    Layout.maximumWidth: 520
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    color: Theme.secondaryText
                    text: qsTr("Nextcloud Photos uploads new photos and videos from the folders you choose, such as your camera roll, and skips everything that is already on your Nextcloud.")
                }
                Button {
                    Layout.alignment: Qt.AlignHCenter
                    text: qsTr("Set Up Backup…")
                    highlighted: true
                    onClicked: Navigator.openSettingsPage("backup")
                }
            }

            // State card
            Card {
                visible: Backup.enabled
                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: Theme.spacingXxl
                    spacing: Theme.spacingM
                    RowLayout {
                        spacing: Theme.spacingL
                        Layout.fillWidth: true
                        Icon {
                            iconId: Backup.phase === "upToDate" ? "check" : Backup.phase === "paused" ? "pause"
                                    : Backup.phase === "failed" || Backup.phase === "incomplete" ? "info" : "upload"
                            size: 22
                            color: Backup.phase === "failed" || Backup.phase === "incomplete" ? Theme.danger
                                   : Backup.phase === "upToDate" ? Theme.success : Theme.accent
                        }
                        ColumnLayout {
                            spacing: 2
                            Layout.fillWidth: true
                            Label {
                                textFormat: Text.PlainText
                                text: Backup.stateText
                                font: Theme.sectionFont
                                Layout.fillWidth: true
                                elide: Text.ElideRight
                            }
                            Label {
                                textFormat: Text.PlainText
                                text: qsTr("To %1 on %2").arg(Backup.folder).arg(Backup.accountName)
                                color: Theme.secondaryText
                                font: Theme.smallFont
                                Layout.fillWidth: true
                                elide: Text.ElideMiddle
                            }
                        }
                    }
                    ProgressBar {
                        Layout.fillWidth: true
                        visible: Backup.running
                        indeterminate: Backup.phase === "scanning" || Backup.phase === "reconciling"
                        value: Backup.progress
                    }
                    RowLayout {
                        visible: Backup.phase === "uploading" && Backup.currentPath.length > 0
                        spacing: Theme.spacingL
                        Image {
                            Layout.preferredWidth: 40
                            Layout.preferredHeight: 40
                            fillMode: Image.PreserveAspectCrop
                            asynchronous: true
                            sourceSize: Qt.size(80, 80)
                            source: Backup.currentPath.length > 0 ? "image://local/" + encodeURIComponent(Backup.currentPath) + "?max=128" : ""
                        }
                        Label {
                            textFormat: Text.PlainText
                            text: Backup.currentName
                            Layout.fillWidth: true
                            elide: Text.ElideMiddle
                        }
                    }
                    Label {
                        textFormat: Text.PlainText
                        Layout.fillWidth: true
                        // Before the first run the summary card says what is already on the server.
                        visible: text.length > 0 && !Backup.awaitingConfirmation
                        text: Backup.detailText
                        color: Theme.secondaryText
                        font: Theme.smallFont
                        wrapMode: Text.Wrap
                    }
                    Label {
                        textFormat: Text.PlainText
                        Layout.fillWidth: true
                        visible: Backup.paused && Backup.pauseReason.length > 0 && Backup.phase !== "paused"
                        text: Backup.pauseReason
                        color: Theme.secondaryText
                        font: Theme.smallFont
                    }
                }
            }

            // First run: what reconciliation found (Apple §7.18.4).
            Card {
                visible: Backup.enabled && Backup.awaitingConfirmation
                accent: true
                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: Theme.spacingXxl
                    spacing: Theme.spacingL
                    Label {
                        textFormat: Text.PlainText
                        text: qsTr("Already on your server: %1 · Will upload: %2")
                              .arg(Backup.alreadyOnServer.toLocaleString(Qt.locale(), "f", 0))
                              .arg(Backup.willUpload.toLocaleString(Qt.locale(), "f", 0))
                        font: Theme.sectionFont
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                    }
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        color: Theme.secondaryText
                        text: qsTr("Photos that the Nextcloud apps, the web or another computer already uploaded are recognised by their capture time, size and name, and are not uploaded again.")
                    }
                    RowLayout {
                        spacing: Theme.spacingM
                        Button {
                            text: qsTr("Start Backup")
                            highlighted: true
                            onClicked: Backup.confirmFirstRun()
                        }
                        Button {
                            text: page.showDetails ? qsTr("Hide Details") : qsTr("Details")
                            flat: true
                            onClicked: page.showDetails = !page.showDetails
                        }
                    }
                }
            }

            // Backup you can see (§8.1.5): what is not on the server yet, from local thumbnails.
            Section {
                visible: Backup.enabled && (Backup.waiting.length + Backup.failed.length) > 0
                title: qsTr("Not backed up yet")
                count: (Backup.counts.pending || 0) + (Backup.counts.failed || 0)
                Flow {
                    Layout.fillWidth: true
                    spacing: Theme.spacingXs
                    Repeater {
                        model: Backup.failed.concat(Backup.waiting).slice(0, 120)
                        delegate: LocalTile {
                            required property var modelData
                            entry: modelData
                        }
                    }
                }
            }

            Section {
                visible: Backup.enabled && Backup.failed.length > 0
                title: qsTr("Couldn't be uploaded")
                count: Backup.counts.failed || 0
                Repeater {
                    model: Backup.failed
                    delegate: FileRow {
                        required property var modelData
                        entry: modelData
                        detail: modelData.error
                        warning: true
                    }
                }
            }

            Section {
                visible: Backup.enabled && page.showDetails && Backup.waiting.length > 0
                //: Section title: files that wait to be uploaded
                title: qsTr("Waiting")
                count: Backup.counts.pending || 0
                Repeater {
                    model: Backup.waiting
                    delegate: FileRow {
                        required property var modelData
                        entry: modelData
                        detail: App.formatDate(modelData.time, true)
                    }
                }
            }

            Section {
                visible: Backup.enabled && Backup.onlineOnly.length > 0
                title: qsTr("Online only")
                count: Backup.counts.onlineOnly || 0
                note: qsTr("These files are in your OneDrive or iCloud and not on this computer. Turn on “Download online-only files” for the folder in the backup settings to back them up.")
                collapsed: true
                Repeater {
                    model: Backup.onlineOnly
                    delegate: FileRow {
                        required property var modelData
                        entry: modelData
                        detail: modelData.path
                    }
                }
            }

            Section {
                visible: Backup.enabled && Backup.desktopClient.length > 0
                title: qsTr("Synced by the Nextcloud desktop client")
                count: Backup.counts.desktopClient || 0
                note: qsTr("These files lie in a folder the desktop client syncs; it uploads them.")
                collapsed: true
                Repeater {
                    model: Backup.desktopClient
                    delegate: FileRow {
                        required property var modelData
                        entry: modelData
                        detail: modelData.path
                    }
                }
            }

            Section {
                visible: Backup.enabled && Backup.recent.length > 0
                title: qsTr("Recently uploaded")
                collapsed: true
                Repeater {
                    model: Backup.recent
                    delegate: FileRow {
                        required property var modelData
                        entry: modelData
                        detail: modelData.serverPath
                    }
                }
            }

            // Devices (§8.2)
            Section {
                visible: Backup.devices.length > 0
                title: qsTr("Connected devices")
                Repeater {
                    model: Backup.devices
                    delegate: RowLayout {
                        id: rowDelegate
                        required property var modelData
                        Layout.fillWidth: true
                        spacing: Theme.spacingL
                        Icon { iconId: "device"; size: 20; color: Theme.secondaryText }
                        ColumnLayout {
                            spacing: 0
                            Layout.fillWidth: true
                            Label { textFormat: Text.PlainText; text: rowDelegate.modelData.label; Layout.fillWidth: true; elide: Text.ElideRight }
                            Label { textFormat: Text.PlainText; text: rowDelegate.modelData.root; color: Theme.secondaryText; font: Theme.smallFont; Layout.fillWidth: true; elide: Text.ElideMiddle }
                        }
                        Button {
                            text: qsTr("Import…")
                            onClicked: Backup.openImport(rowDelegate.modelData.id)
                        }
                    }
                }
            }

            Item { implicitHeight: 24 }
        }
    }

    component Card: Rectangle {
        property bool accent: false
        default property alias content: holder.data
        Layout.fillWidth: true
        Layout.leftMargin: Theme.margin
        Layout.rightMargin: Theme.margin
        // The content is one layout filling the card; its implicit height decides the card's.
        implicitHeight: (holder.children.length > 0 ? holder.children[0].implicitHeight : 0) + 32
        radius: Theme.cardRadius
        color: accent ? Qt.rgba(Theme.accent.r, Theme.accent.g, Theme.accent.b, 0.10)
                      : (Theme.dark ? Qt.rgba(1, 1, 1, 0.05) : Qt.rgba(0, 0, 0, 0.035))
        border.color: Theme.separator
        border.width: Theme.isWindows || Theme.isKde ? 1 : 0
        Item {
            id: holder
            anchors.fill: parent
        }
    }

    component Section: ColumnLayout {
        id: section
        property string title
        property int count: -1
        property string note
        property bool collapsed: false
        default property alias content: body.data
        Layout.fillWidth: true
        Layout.leftMargin: Theme.margin
        Layout.rightMargin: Theme.margin
        spacing: Theme.spacingM
        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.spacingS
            Label {
                textFormat: Text.PlainText
                text: section.title
                font: Theme.sectionFont
            }
            Label {
                textFormat: Text.PlainText
                visible: section.count >= 0
                text: section.count.toLocaleString(Qt.locale(), "f", 0)
                color: Theme.secondaryText
            }
            Item { Layout.fillWidth: true }
            IconToolButton {
                iconId: "forward"
                icon.width: 14
                icon.height: 14
                rotation: section.collapsed ? 0 : 90
                onClicked: section.collapsed = !section.collapsed
                //: Verb: expands a collapsed section (the opposite is "Hide")
                Accessible.name: section.collapsed ? qsTr("Show") : qsTr("Hide")
                ToolTip.visible: hovered || visualFocus
                ToolTip.delay: 600
                ToolTip.text: Accessible.name
            }
        }
        Label {
            textFormat: Text.PlainText
            visible: section.note.length > 0 && !section.collapsed
            Layout.fillWidth: true
            text: section.note
            wrapMode: Text.Wrap
            color: Theme.secondaryText
            font: Theme.smallFont
        }
        ColumnLayout {
            id: body
            visible: !section.collapsed
            Layout.fillWidth: true
            spacing: 2
        }
    }

    component FileRow: RowLayout {
        id: fileRow
        property var entry
        property string detail
        property bool warning: false
        Layout.fillWidth: true
        spacing: Theme.spacingL
        Image {
            Layout.preferredWidth: 32
            Layout.preferredHeight: 32
            fillMode: Image.PreserveAspectCrop
            asynchronous: true
            sourceSize: Qt.size(64, 64)
            source: fileRow.entry && fileRow.entry.url ? fileRow.entry.url + "?max=64" : ""
        }
        ColumnLayout {
            spacing: 0
            Layout.fillWidth: true
            Label { textFormat: Text.PlainText; text: fileRow.entry ? fileRow.entry.name : ""; Layout.fillWidth: true; elide: Text.ElideMiddle }
            Label {
                textFormat: Text.PlainText
                text: fileRow.detail
                visible: fileRow.detail.length > 0
                color: fileRow.warning ? Theme.danger : Theme.secondaryText
                font: Theme.smallFont
                Layout.fillWidth: true
                elide: Text.ElideMiddle
            }
        }
        IconToolButton {
            iconId: "folder"
            icon.width: 16
            icon.height: 16
            visible: fileRow.entry && fileRow.entry.path.length > 0
            onClicked: Backup.openLocalFolder(fileRow.entry.path)
            ToolTip.visible: hovered || visualFocus
            Accessible.name: ToolTip.text
            ToolTip.delay: 600
            ToolTip.text: Theme.isWindows ? qsTr("Show in Explorer") : Theme.isMac ? qsTr("Show in Finder") : qsTr("Show in File Manager")
        }
    }

    component LocalTile: Item {
        id: localTile
        property var entry
        width: 112
        height: 112
        Rectangle { anchors.fill: parent; color: Theme.placeholder; radius: 2 }
        Image {
            anchors.fill: parent
            fillMode: Image.PreserveAspectCrop
            asynchronous: true
            sourceSize: Qt.size(224, 224)
            source: localTile.entry && localTile.entry.url ? localTile.entry.url + "?max=256" : ""
        }
        // "Not backed up" badge (Apple §21.1.1: icloud.slash), or the failure mark.
        Rectangle {
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: Theme.spacingXs
            width: 22
            height: 22
            radius: height / 2
            color: localTile.entry && localTile.entry.attempts > 0 ? Theme.dangerFill : Theme.badgeBackground
            Icon {
                anchors.centerIn: parent
                iconId: localTile.entry && localTile.entry.attempts > 0 ? "info" : "upload"
                size: 13
                color: Theme.overlayText
            }
        }
        Icon {
            visible: localTile.entry && localTile.entry.isVideo
            anchors.left: parent.left
            anchors.bottom: parent.bottom
            anchors.margins: 5
            iconId: "video"
            size: 14
            color: Theme.overlayText
        }
        ToolTip.visible: tileMouse.containsMouse
        ToolTip.delay: 500
        ToolTip.text: entry ? (entry.attempts > 0 ? entry.name + "\n" + entry.error : entry.name + "\n" + qsTr("Not backed up")) : ""
        MouseArea {
            id: tileMouse
            anchors.fill: parent
            hoverEnabled: true
            onDoubleClicked: Qt.openUrlExternally(App.fileUrl(localTile.entry.path))
        }
        Accessible.name: entry ? entry.name + ", " + qsTr("Not backed up") : ""
    }
}
