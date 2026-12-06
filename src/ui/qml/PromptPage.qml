// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// Weekly photo prompts (Apple §16.7.3, Apple §16.7.3): this week's theme for everyone, the photos taken this week to add
/// to the album "Prompt: <theme>" (shared with the Apple app), the past prompts, and the weekly reminder. Off by default.
Page {
    id: page
    readonly property var grid: null
    property var chosen: ({})
    readonly property int chosenCount: Object.keys(chosen).length
    readonly property alias promptModel: prompts

    background: Rectangle { color: Theme.contentBackground }

    PromptModel {
        id: prompts
        session: App.session
        onAdded: (count, albumName) => { page.chosen = ({}); Notifier.showMessage(qsTr("Added %n photo(s) to “%1”.", "", count).arg(albumName)) }
    }
    MediaModel {
        id: weekPhotos
        session: App.session
        source: "ids"
        key: prompts.weekItems
    }

    function toggle(fileId) {
        const next = Object.assign({}, chosen)
        if (next[fileId]) delete next[fileId]
        else next[fileId] = true
        chosen = next
    }
    function openAlbum(entry) {
        if (entry.albumId.length > 0)
            Navigator.navigate("album", { albumId: entry.albumId, title: entry.albumName })
    }

    function automation(argument) {
        const parts = argument.split(" ")
        switch (parts[0]) {
        case "enable": prompts.enabled = parts[1] !== "off"; return String(prompts.enabled)
        case "reminders": prompts.remindersEnabled = parts[1] !== "off"; return String(prompts.remindersEnabled)
        case "choose": parts.slice(1).forEach(i => page.toggle(weekPhotos.fileIdAt(parseInt(i)))); return String(page.chosenCount)
        case "add": prompts.addPhotos(Object.keys(page.chosen).map(k => parseInt(k))); return "adding"
        case "remind": return String(prompts.remindIfDue(true))
        case "state": return JSON.stringify({ enabled: prompts.enabled, current: prompts.current, week: prompts.weekCount,
                                              added: prompts.addedIds.length, history: prompts.history.length })
        }
        return "unknown"
    }

    header: PageHeader {
        title: qsTr("Weekly Prompt")
        subtitle: prompts.enabled ? prompts.current.dates : ""
        showBack: page.StackView.view && page.StackView.view.depth > 1
        onBackClicked: page.StackView.view.pop()
        HeaderButton {
            visible: prompts.enabled
            text: page.chosenCount > 0 ? qsTr("Add %n Photo(s)", "", page.chosenCount) : qsTr("Add Photos")
            iconId: "add"
            primary: true
            enabled: page.chosenCount > 0
            onClicked: prompts.addPhotos(Object.keys(page.chosen).map(k => parseInt(k)))
        }
        HeaderButton {
            visible: prompts.enabled
            id: moreButton
            //: Button that opens a menu with further commands
            text: qsTr("More")
            iconId: "more"
            onClicked: moreMenu.popup(moreButton, 0, moreButton.height)
            Menu {
                id: moreMenu
                MenuItem {
                    text: qsTr("Remind Me Each Week")
                    checkable: true
                    checked: prompts.remindersEnabled
                    onTriggered: prompts.remindersEnabled = !prompts.remindersEnabled
                }
                MenuSeparator {}
                MenuItem { text: qsTr("Turn Off Weekly Prompts"); onTriggered: prompts.enabled = false }
            }
        }
    }

    // MARK: The invitation while prompts are off
    ColumnLayout {
        anchors.centerIn: parent
        width: Math.min(parent.width - 48, 480)
        visible: !prompts.enabled
        spacing: Theme.spacingXl
        Icon { iconId: "prompt"; size: 52; color: Theme.accent; Layout.alignment: Qt.AlignHCenter }
        Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            font: Theme.headingFont
            wrapMode: Text.Wrap
            text: qsTr("A Photo Idea Every Week")
        }
        Label {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            color: Theme.secondaryText
            text: qsTr("Each week has a theme — this week it's “%1”. Everyone gets the same one, so your family can play along. Your photos go into an album for each theme.").arg(prompts.current.title || "")
        }
        Button {
            Layout.alignment: Qt.AlignHCenter
            text: qsTr("Turn On")
            highlighted: true
            onClicked: prompts.enabled = true
        }
    }

    // MARK: This week and the past weeks
    ScrollView {
        anchors.fill: parent
        visible: prompts.enabled
        contentWidth: availableWidth
        ColumnLayout {
            width: parent.width
            spacing: Theme.spacing

            Rectangle {
                Layout.fillWidth: true
                Layout.margins: Theme.margin
                implicitHeight: themeColumn.implicitHeight + 40
                radius: Theme.cardRadius
                gradient: Gradient {
                    orientation: Gradient.Horizontal
                    GradientStop { position: 0; color: Theme.isWindows ? "#0067c0" : "#0082c9" }
                    GradientStop { position: 1; color: "#3aa8e8" }
                }
                ColumnLayout {
                    id: themeColumn
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.margins: 20
                    spacing: Theme.spacingXs
                    Label { text: qsTr("This week"); color: "#ddffffff"; font: Theme.captionFont }
                    Label { textFormat: Text.PlainText; text: prompts.current.title || ""; color: Theme.textOnAccent; font.pixelSize: Theme.fontSize(34); font.weight: Font.Bold }
                    Label { textFormat: Text.PlainText; Layout.fillWidth: true; text: prompts.current.hint || ""; color: Theme.textOnAccent; wrapMode: Text.Wrap; font: Theme.sectionFont }
                    Label {
                        textFormat: Text.PlainText
                        Layout.topMargin: Theme.spacingS
                        color: "#eeffffff"
                        text: (prompts.current.dates || "") + " · " + (prompts.current.added > 0
                              ? qsTr("%n photo(s) added", "", prompts.current.added) : qsTr("No photos added yet"))
                    }
                }
                // The card opens this week's album once photos are in it: a button for the keyboard and screen
                // readers too (a Tab stop, Return or Space, a focus ring).
                id: themeCard
                readonly property bool opensAlbum: prompts.current.added > 0
                activeFocusOnTab: opensAlbum
                Accessible.role: opensAlbum ? Accessible.Button : Accessible.Grouping
                Accessible.name: opensAlbum ? qsTr("Open the album of “%1”").arg(prompts.current.title || "")
                                            : qsTr("This week: %1").arg(prompts.current.title || "")
                Accessible.onPressAction: if (opensAlbum) page.openAlbum(prompts.current)
                Keys.onReturnPressed: if (opensAlbum) page.openAlbum(prompts.current)
                Keys.onEnterPressed: if (opensAlbum) page.openAlbum(prompts.current)
                Keys.onSpacePressed: if (opensAlbum) page.openAlbum(prompts.current)
                Rectangle {
                    anchors.fill: parent
                    anchors.margins: -3
                    radius: parent.radius + 3
                    color: "transparent"
                    border.width: themeCard.activeFocus ? 2 : 0
                    border.color: Theme.accent
                }
                MouseArea {
                    anchors.fill: parent
                    enabled: themeCard.opensAlbum
                    cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                    onClicked: page.openAlbum(prompts.current)
                }
            }

            Label {
                Layout.leftMargin: Theme.margin
                text: qsTr("Your photos this week")
                font: Theme.sectionFont
            }
            Label {
                Layout.leftMargin: Theme.margin
                Layout.rightMargin: Theme.margin
                Layout.fillWidth: true
                visible: prompts.weekCount === 0
                wrapMode: Text.Wrap
                color: Theme.secondaryText
                text: qsTr("Photos you take this week show up here; choose the ones that fit the theme.")
            }
            GridView {
                id: weekGrid
                Layout.fillWidth: true
                Layout.leftMargin: Theme.margin
                Layout.rightMargin: Theme.margin
                Layout.preferredHeight: Math.min(contentHeight, 3 * cellHeight)
                visible: prompts.weekCount > 0
                interactive: contentHeight > height
                clip: true
                cellWidth: Math.floor(width / Math.max(1, Math.floor(width / 150)))
                cellHeight: cellWidth
                model: weekPhotos
                delegate: Item {
                    id: tile
                    required property int index
                    required property var fileId
                    readonly property bool added: prompts.addedIds.indexOf(fileId) >= 0
                    readonly property bool picked: !!page.chosen[fileId]
                    width: weekGrid.cellWidth
                    height: weekGrid.cellHeight
                    Image {
                        anchors.fill: parent
                        anchors.margins: 2
                        source: weekPhotos.previewSource(tile.index, 256)
                        fillMode: Image.PreserveAspectCrop
                        asynchronous: true
                        opacity: tile.added ? 0.55 : 1
                    }
                    Rectangle {
                        anchors.fill: parent
                        anchors.margins: 2
                        color: "transparent"
                        border.color: Theme.accent
                        border.width: tile.picked ? 4 : 0
                    }
                    Rectangle {
                        visible: tile.picked || tile.added
                        anchors.right: parent.right
                        anchors.bottom: parent.bottom
                        anchors.margins: Theme.spacingM
                        width: 24; height: 24; radius: height / 2
                        color: tile.added ? "#808080" : Theme.accent
                        border.color: "white"
                        border.width: 2
                        Icon { anchors.centerIn: parent; iconId: "check"; size: 14; color: Theme.textOnAccent }
                    }
                    // A photo to choose: a check box for the keyboard (Tab, Space) and screen readers.
                    activeFocusOnTab: !tile.added
                    Accessible.role: Accessible.CheckBox
                    Accessible.name: tile.added ? qsTr("Photo %1, already added").arg(tile.index + 1) : qsTr("Photo %1").arg(tile.index + 1)
                    Accessible.checkable: !tile.added
                    Accessible.checked: tile.picked || tile.added
                    Accessible.onToggleAction: if (!tile.added) page.toggle(tile.fileId)
                    Accessible.onPressAction: if (!tile.added) page.toggle(tile.fileId)
                    Keys.onSpacePressed: if (!tile.added) page.toggle(tile.fileId)
                    Keys.onReturnPressed: if (!tile.added) page.toggle(tile.fileId)
                    Rectangle {
                        anchors.fill: parent
                        color: "transparent"
                        border.width: tile.activeFocus ? 2 : 0
                        border.color: Theme.accent
                    }
                    MouseArea {
                        anchors.fill: parent
                        enabled: !tile.added
                        cursorShape: Qt.PointingHandCursor
                        onClicked: page.toggle(tile.fileId)
                    }
                    ToolTip.visible: hoverArea.hovered && tile.added
                    ToolTip.text: qsTr("Already added")
                    HoverHandler { id: hoverArea }
                }
            }

            Label {
                Layout.leftMargin: Theme.margin
                Layout.topMargin: Theme.spacingM
                visible: prompts.history.length > 0
                text: qsTr("Past Prompts")
                font: Theme.sectionFont
            }
            Repeater {
                model: prompts.history
                delegate: ItemDelegate {
                    id: pastRow
                    required property var modelData
                    Layout.fillWidth: true
                    Layout.leftMargin: Theme.margin - 8
                    Layout.rightMargin: Theme.margin - 8
                    enabled: modelData.added > 0
                    onClicked: page.openAlbum(modelData)
                    contentItem: RowLayout {
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 0
                            Label { textFormat: Text.PlainText; text: pastRow.modelData.title; font.weight: Font.DemiBold }
                            Label { textFormat: Text.PlainText; text: pastRow.modelData.dates; color: Theme.secondaryText; font: Theme.smallFont }
                        }
                        Label {
                            text: pastRow.modelData.added > 0 ? qsTr("%n photo(s)", "", pastRow.modelData.added) : qsTr("Skipped")
                            color: Theme.secondaryText
                        }
                    }
                }
            }
            Item { implicitHeight: 16 }
        }
    }
}
