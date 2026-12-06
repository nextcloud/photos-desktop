// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// Family library (Apple §16.7.2, Apple §16.7.2): set up a folder the family shares and who the family is, then get
/// suggestions of your own photos that belong there. A tap on "Move 14" / "Copy 14" is the confirmation; nothing
/// happens on its own, and photos you moved, copied or dismissed are not suggested again.
Page {
    id: page
    readonly property var grid: null
    property bool settingUp: !family.configured
    property string chosenFolder: family.folder
    property var chosenMembers: family.members
    readonly property alias familyModel: family

    background: Rectangle { color: Theme.contentBackground }

    FamilyModel {
        id: family
        session: App.session
        onShared: (count, moved, folder) => Notifier.showMessage(moved ? qsTr("Moved %n photo(s) to “%1”.", "", count).arg(folder.split("/").pop())
                                                                     : qsTr("Copied %n photo(s) to “%1”.", "", count).arg(folder.split("/").pop()))
        onFailed: message => Notifier.showMessage(message)
    }
    Component.onCompleted: if (settingUp) family.findFolders()

    function openPhotos(title, csv) {
        page.StackView.view.push(collectionComponent, { title: title, source: "ids", key: csv })
    }
    Component { id: collectionComponent; CollectionPage {} }

    function automation(argument) {
        const parts = argument.split(" ")
        const rest = parts.slice(1).join(" ")
        switch (parts[0]) {
        case "find": family.findFolders(); return "searching"
        case "folder": family.setFolder(rest); page.settingUp = false; return family.folder
        case "mode": family.mode = parts[1]; return family.mode
        case "members": family.setMembers(rest.length > 0 ? rest.split("|") : []); return family.members.join("|") // testdata
        case "setup": page.settingUp = parts[1] !== "off"; if (page.settingUp) family.findFolders(); return String(page.settingUp)
        case "share": {
            const s = family.suggestions[parseInt(parts[1]) || 0]
            if (!s) return "none"
            family.share(family.idsOf(s.fileIds))
            return String(s.count)
        }
        case "dismiss": {
            const s = family.suggestions[parseInt(parts[1]) || 0]
            if (!s) return "none"
            family.dismiss(family.idsOf(s.fileIds))
            return String(s.count)
        }
        case "forget": family.forgetDismissed(); return "forgotten"
        case "refresh": family.refresh(); return "refreshing"
        case "state": return JSON.stringify({ folder: family.folder, mode: family.mode, members: family.members, choices: family.folderChoices,
                                              suggestions: family.suggestions.map(s => s.title + " [" + s.count + "]"),
                                              loading: family.loading, busy: family.busy, dismissed: family.dismissedCount,
                                              outside: family.folderOutsideLibrary })
        }
        return "unknown"
    }

    header: PageHeader {
        title: qsTr("Family Library")
        subtitle: page.settingUp ? qsTr("Set up") : family.folder.length > 0 ? family.folder.split("/").pop() : ""
        showBack: page.StackView.view && page.StackView.view.depth > 1
        onBackClicked: page.StackView.view.pop()
        HeaderButton {
            visible: !page.settingUp
            text: qsTr("Refresh")
            iconId: "refresh"
            enabled: !family.loading
            onClicked: family.refresh()
        }
        HeaderButton {
            id: moreButton
            visible: !page.settingUp
            //: Button that opens a menu with further commands
            text: qsTr("More")
            iconId: "more"
            onClicked: familyMenu.popup(moreButton, 0, moreButton.height)
            Menu {
                id: familyMenu
                MenuItem { text: qsTr("Change Family Folder and Members…"); onTriggered: { page.settingUp = true; family.findFolders() } }
                MenuItem {
                    text: qsTr("Suggest Dismissed Photos Again")
                    enabled: family.dismissedCount > 0
                    onTriggered: family.forgetDismissed()
                }
            }
        }
    }

    // MARK: Setup
    ScrollView {
        anchors.fill: parent
        visible: page.settingUp
        contentWidth: availableWidth
        ColumnLayout {
            width: Math.min(parent.width, 720)
            spacing: Theme.spacing
            Item { implicitHeight: 8 }
            Label {
                Layout.leftMargin: Theme.margin
                Layout.rightMargin: Theme.margin
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: Theme.secondaryText
                text: qsTr("Choose a folder you share with your family. Photos of days and places the folder already has, and photos of the people you choose, are suggested for it.")
            }

            Label { Layout.leftMargin: Theme.margin; text: qsTr("Family Folder"); font: Theme.sectionFont }
            BusyIndicator { Layout.leftMargin: Theme.margin; running: family.searchingFolders; visible: running }
            ButtonGroup { id: folderGroup }
            Repeater {
                model: family.folderChoices
                delegate: RadioButton {
                    required property var modelData
                    Layout.leftMargin: Theme.margin
                    ButtonGroup.group: folderGroup
                    checked: page.chosenFolder === modelData.path
                    text: modelData.name + "  —  " + modelData.label
                    onClicked: page.chosenFolder = modelData.path
                }
            }
            Label {
                Layout.leftMargin: Theme.margin
                Layout.rightMargin: Theme.margin
                Layout.fillWidth: true
                visible: !family.searchingFolders && family.folderChoices.length === 0
                wrapMode: Text.Wrap
                color: Theme.secondaryText
                text: qsTr("No shared folder you can add to was found. Share a folder with your family in Nextcloud Files (or ask them to share one with you), then look again.")
            }
            Button {
                Layout.leftMargin: Theme.margin
                text: qsTr("Look Again")
                enabled: !family.searchingFolders
                onClicked: family.findFolders()
            }

            Label { Layout.leftMargin: Theme.margin; Layout.topMargin: Theme.spacingM; text: qsTr("Family Members"); font: Theme.sectionFont }
            Flow {
                Layout.leftMargin: Theme.margin
                Layout.rightMargin: Theme.margin
                Layout.fillWidth: true
                spacing: Theme.spacingS
                Repeater {
                    model: family.people
                    delegate: CheckBox {
                        required property var modelData
                        text: modelData.name
                        checked: page.chosenMembers.indexOf(modelData.name) >= 0
                        onToggled: {
                            const next = page.chosenMembers.filter(n => n !== modelData.name)
                            if (checked) next.push(modelData.name)
                            page.chosenMembers = next
                        }
                    }
                }
            }
            Label {
                Layout.leftMargin: Theme.margin
                Layout.rightMargin: Theme.margin
                Layout.fillWidth: true
                visible: family.people.length === 0
                wrapMode: Text.Wrap
                color: Theme.secondaryText
                text: App.session && App.session.features.recognize ? qsTr("Name people in People to choose them here.")
                                                                     : qsTr("Your server has no face recognition; suggestions come from shared days and places.")
            }

            Label { Layout.leftMargin: Theme.margin; Layout.topMargin: Theme.spacingM; text: qsTr("When Sharing Photos"); font: Theme.sectionFont }
            ButtonGroup { id: modeGroup }
            RadioButton {
                Layout.leftMargin: Theme.margin
                ButtonGroup.group: modeGroup
                text: qsTr("Move them into the family folder")
                checked: family.mode === "move"
                onClicked: family.mode = "move"
            }
            RadioButton {
                Layout.leftMargin: Theme.margin
                ButtonGroup.group: modeGroup
                text: qsTr("Copy them (keep your own copy)")
                checked: family.mode === "copy"
                onClicked: family.mode = "copy"
            }
            Button {
                Layout.leftMargin: Theme.margin
                Layout.topMargin: Theme.spacingM
                text: qsTr("Use This Folder")
                highlighted: enabled
                enabled: page.chosenFolder.length > 0
                onClicked: {
                    family.setFolder(page.chosenFolder)
                    family.setMembers(page.chosenMembers)
                    page.settingUp = false
                }
            }
            Item { implicitHeight: 16 }
        }
    }

    // MARK: Suggestions
    ScrollView {
        anchors.fill: parent
        visible: !page.settingUp
        contentWidth: availableWidth
        ColumnLayout {
            width: parent.width
            spacing: Theme.spacingXl
            Item { implicitHeight: 4 }
            Label {
                Layout.leftMargin: Theme.margin
                Layout.rightMargin: Theme.margin
                Layout.fillWidth: true
                visible: family.folderOutsideLibrary && family.mode === "move"
                wrapMode: Text.Wrap
                color: Theme.secondaryText
                text: qsTr("The family folder is not one of your timeline folders: moved photos leave your Library.")
            }
            Label {
                textFormat: Text.PlainText
                Layout.leftMargin: Theme.margin
                visible: family.busy
                text: family.progressText
                color: Theme.secondaryText
            }
            Repeater {
                model: family.suggestions
                delegate: Rectangle {
                    id: card
                    required property var modelData
                    Layout.fillWidth: true
                    Layout.leftMargin: Theme.margin
                    Layout.rightMargin: Theme.margin
                    implicitHeight: cardColumn.implicitHeight + 28
                    radius: Theme.cardRadius
                    color: Theme.placeholder
                    ColumnLayout {
                        id: cardColumn
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.margins: 14
                        spacing: Theme.spacingL
                        RowLayout {
                            spacing: Theme.spacingXs
                            Repeater {
                                model: card.modelData.previews
                                delegate: Image {
                                    required property string modelData
                                    Layout.preferredWidth: 110
                                    Layout.preferredHeight: 110
                                    source: modelData
                                    fillMode: Image.PreserveAspectCrop
                                    asynchronous: true
                                    sourceSize: Qt.size(220, 220)
                                }
                            }
                        }
                        Label { textFormat: Text.PlainText; Layout.fillWidth: true; text: card.modelData.title; font: Theme.sectionFont; wrapMode: Text.Wrap }
                        Label { textFormat: Text.PlainText; Layout.fillWidth: true; text: card.modelData.subtitle; color: Theme.secondaryText; wrapMode: Text.Wrap }
                        Label {
                            textFormat: Text.PlainText
                            Layout.fillWidth: true
                            text: family.mode === "move" ? qsTr("Move them to “%1”?").arg(family.folder.split("/").pop())
                                                         : qsTr("Copy them to “%1”?").arg(family.folder.split("/").pop())
                        }
                        RowLayout {
                            spacing: Theme.spacingM
                            Button {
                                text: family.mode === "move" ? qsTr("Move %n", "", card.modelData.count) : qsTr("Copy %n", "", card.modelData.count)
                                highlighted: enabled
                                enabled: !family.busy
                                onClicked: family.share(family.idsOf(card.modelData.fileIds))
                            }
                            Button {
                                //: Button, verb: look through the photos suggested for the family library
                                text: qsTr("Review")
                                onClicked: page.openPhotos(card.modelData.title, card.modelData.fileIds)
                            }
                            Button {
                                text: qsTr("Not These")
                                onClicked: family.dismiss(family.idsOf(card.modelData.fileIds))
                            }
                        }
                    }
                }
            }
            ColumnLayout {
                Layout.alignment: Qt.AlignHCenter
                Layout.topMargin: 40
                Layout.maximumWidth: 460
                visible: !family.loading && family.suggestions.length === 0
                spacing: Theme.spacingM
                Icon { iconId: "family"; size: 48; color: Theme.tertiaryText; Layout.alignment: Qt.AlignHCenter }
                Label {
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    color: Theme.secondaryText
                    text: qsTr("No suggestions right now. When you take photos on a day the family folder has photos of, or of your family members, they show up here.")
                }
            }
            BusyIndicator { Layout.alignment: Qt.AlignHCenter; running: family.loading; visible: running }
            Item { implicitHeight: 16 }
        }
    }
}
