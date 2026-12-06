// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// People found by Recognize (Apple §7.9, PE-1–PE-3): named people by number of photos, then the unnamed ones
/// grouped below ("Add name"). Shown only when the server has Recognize.
Page {
    id: page
    readonly property var grid: null

    background: Rectangle { color: Theme.contentBackground }

    LabelActions {
        id: actions
        session: App.session
    }
    PersonModel {
        id: named
        session: App.session
        filter: "named"
    }
    PersonModel {
        id: unnamed
        session: App.session
        filter: "unnamed"
    }

    function openPerson(name, isNamed) {
        StackView.view.push(personPage, { personName: name, isNamed: isNamed })
    }

    Component { id: personPage; PersonPage {} }

    header: PageHeader {
        title: qsTr("People")
        subtitle: named.count + unnamed.count > 0 ? qsTr("%n person(s)", "", named.count + unnamed.count) : ""
        HeaderButton {
            text: qsTr("Refresh")
            iconId: "refresh"
            enabled: !actions.refreshing
            onClicked: actions.refreshLabels(true)
        }
    }

    ScrollView {
        id: scroll
        anchors.fill: parent
        contentWidth: availableWidth
        visible: named.count + unnamed.count > 0 && actions.peopleState !== 2

        ColumnLayout {
            width: scroll.availableWidth
            spacing: Theme.spacingM

            Item { implicitHeight: Theme.margin - 8 }

            Flow {
                Layout.fillWidth: true
                Layout.leftMargin: Theme.margin
                Layout.rightMargin: Theme.margin
                spacing: Theme.spacingXl
                Repeater {
                    model: named
                    delegate: PersonTile {}
                }
            }

            Label {
                visible: unnamed.count > 0
                Layout.leftMargin: Theme.margin
                Layout.topMargin: named.count > 0 ? 16 : 0
                text: qsTr("Unnamed")
                font: Theme.sectionFont
            }
            Label {
                visible: unnamed.count > 0
                Layout.leftMargin: Theme.margin
                Layout.rightMargin: Theme.margin
                Layout.fillWidth: true
                text: qsTr("People your server found but nobody named yet. Give them a name to find them in search.")
                color: Theme.secondaryText
                font: Theme.smallFont
                wrapMode: Text.Wrap
            }
            Flow {
                visible: unnamed.count > 0
                Layout.fillWidth: true
                Layout.leftMargin: Theme.margin
                Layout.rightMargin: Theme.margin
                spacing: Theme.spacingXl
                Repeater {
                    model: unnamed
                    delegate: PersonTile { coverSize: 88 }
                }
            }
            Item { implicitHeight: Theme.margin }
        }
    }

    // Empty, not-allowed and loading states (Apple PE-1).
    ColumnLayout {
        anchors.centerIn: parent
        width: Math.min(parent.width - 48, 440)
        visible: !scroll.visible && !busy.running
        spacing: Theme.spacingL
        Icon {
            Layout.alignment: Qt.AlignHCenter
            iconId: "people"
            size: 56
            color: Theme.tertiaryText
        }
        Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            font: Theme.titleFont
            wrapMode: Text.Wrap
            text: actions.peopleState === 2 ? qsTr("People aren't available")
                                            : actions.peopleState === 3 ? qsTr("Couldn't load people") : qsTr("No people yet")
        }
        Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            color: Theme.secondaryText
            wrapMode: Text.Wrap
            text: actions.peopleState === 2
                  ? qsTr("Your server doesn't allow apps to access people yet. An administrator can enable it for apps.")
                  : qsTr("Recognize on your server finds faces in your photos and groups them into people. It can take a while after photos are uploaded.")
        }
        Button {
            Layout.alignment: Qt.AlignHCenter
            visible: actions.peopleState >= 2
            text: qsTr("Try Again")
            onClicked: actions.refreshLabels(true)
        }
    }
    BusyIndicator {
        id: busy
        anchors.centerIn: parent
        running: actions.refreshing && named.count + unnamed.count === 0
        visible: running
    }

    component PersonTile: ItemDelegate {
        id: tile
        required property string name
        required property int itemCount
        required property var cover
        required property string coverEtag
        required property rect faceBox
        required property bool isNamed
        property real coverSize: 120

        width: coverSize + 16
        padding: 0
        hoverEnabled: true
        background: Rectangle {
            color: "transparent"
            radius: Theme.cardRadius
            border.width: tile.visualFocus ? 2 : 0
            border.color: Theme.accent
        }
        Accessible.name: isNamed ? name : qsTr("Unnamed person")
        focusPolicy: Qt.StrongFocus // d8-quality: a Tab stop, with a focus ring below
        onClicked: page.openPerson(name, isNamed)
        Keys.onReturnPressed: page.openPerson(name, isNamed)

        contentItem: ColumnLayout {
            spacing: Theme.spacingXs
            FaceCover {
                Layout.alignment: Qt.AlignHCenter
                Layout.preferredWidth: tile.coverSize
                Layout.preferredHeight: tile.coverSize
                fileId: tile.cover
                etag: tile.coverEtag
                faceBox: tile.faceBox
                hovered: tile.hovered
            }
            Label {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                text: tile.isNamed ? tile.name : qsTr("Add name")
                color: tile.isNamed ? Theme.text : Theme.accentText // d8-quality: 4.5:1 on white
                font.weight: tile.isNamed ? Font.DemiBold : Font.Normal
                elide: Text.ElideRight
            }
            Label {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                text: qsTr("%n photo(s)", "", tile.itemCount)
                color: Theme.secondaryText
                font: Theme.smallFont
            }
        }

        TapHandler {
            acceptedButtons: Qt.RightButton
            onTapped: tileMenu.popup()
        }
        Menu {
            id: tileMenu
            MenuItem {
                text: tile.isNamed ? qsTr("Rename…") : qsTr("Add Name…")
                onTriggered: renameDialog.ask(tile.name, tile.isNamed)
            }
        }
    }

    Dialog {
        id: renameDialog
        property string personName
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: qsTr("Name")
        standardButtons: Dialog.Cancel | Dialog.Ok
        function ask(name, isNamed) {
            personName = name
            nameField.text = isNamed ? name : ""
            open()
        }
        onOpened: { nameField.selectAll(); nameField.forceActiveFocus() }
        TextField {
            id: nameField
            width: 320
            placeholderText: qsTr("Name")
            Accessible.name: placeholderText
            onAccepted: renameDialog.accept()
        }
        onAccepted: actions.renamePerson(personName, nameField.text)
    }

    Component.onCompleted: actions.refreshLabels(false)

    // testdata: automation ("page refresh", "page state").
    function automation(command) {
        if (command === "refresh") {
            actions.refreshLabels(true)
            return "refreshing"
        }
        // create-finish: "page open <name>" opens a named person.
        if (command.startsWith("open ")) {
            openPerson(command.substring(5), true)
            return "opened"
        }
        return JSON.stringify({ named: named.count, unnamed: unnamed.count, state: actions.peopleState, refreshing: actions.refreshing })
    }
}
