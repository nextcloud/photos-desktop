// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// Sharing an own album (SPEC §7.6, Apple SH-1/SH-2): people and groups of this server, and one public link.
Dialog {
    id: dialog

    property alias albumId: share.albumId

    modal: true
    title: qsTr("Share “%1”").arg(share.title)
    standardButtons: Dialog.Close
    padding: Theme.isWindows ? 24 : 18

    AlbumShareModel {
        id: share
        session: App.session
    }

    onOpened: {
        searchField.text = ""
        searchField.forceActiveFocus()
    }

    ColumnLayout {
        width: 440
        spacing: Theme.spacingL

        // MARK: People
        Label {
            text: qsTr("People and groups")
            font: Theme.sectionFont
        }
        TextField {
            id: searchField
            Layout.fillWidth: true
            placeholderText: qsTr("Add people or groups…")
            Accessible.name: placeholderText
            onTextChanged: share.search(text)
            Keys.onDownPressed: if (results.count > 0) { results.currentIndex = 0; results.forceActiveFocus() }
            onAccepted: if (share.results.length > 0 && !share.results[0].added) dialog.addSharee(share.results[0])
        }
        Frame {
            Layout.fillWidth: true
            visible: searchField.text.trim().length > 0
            padding: 1
            ListView {
                id: results
                implicitHeight: Math.min(contentHeight, 180)
                width: parent.width
                clip: true
                model: share.results
                keyNavigationEnabled: true
                delegate: ItemDelegate {
                    id: rowDelegate
                    required property var modelData
                    required property int index
                    width: ListView.view.width
                    enabled: !modelData.added
                    highlighted: ListView.isCurrentItem && results.activeFocus
                    contentItem: RowLayout {
                        spacing: Theme.spacingL
                        Icon { iconId: rowDelegate.modelData.isGroup ? "shared" : "account"; color: Theme.secondaryText }
                        ColumnLayout {
                            spacing: 0
                            Layout.fillWidth: true
                            Label { textFormat: Text.PlainText; text: rowDelegate.modelData.label; elide: Text.ElideRight; Layout.fillWidth: true }
                            Label {
                                textFormat: Text.PlainText
                                visible: text.length > 0
                                //: Noun: a group of users an album is shared with (not "to group")
                                text: rowDelegate.modelData.isGroup ? qsTr("Group") : rowDelegate.modelData.detail
                                color: Theme.secondaryText
                                font: Theme.smallFont
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                            }
                        }
                        Label {
                            visible: rowDelegate.modelData.added
                            //: Beside a person or group: already one of the people the album is shared with
                            text: qsTr("Added")
                            color: Theme.tertiaryText
                            font: Theme.smallFont
                        }
                    }
                    onClicked: dialog.addSharee(modelData)
                    Keys.onReturnPressed: dialog.addSharee(modelData)
                }
            }
            Label {
                textFormat: Text.PlainText
                anchors.centerIn: parent
                visible: results.count === 0
                padding: Theme.spacingM
                text: share.searching ? qsTr("Searching…")
                                      : share.searchError.length > 0 ? share.searchError : qsTr("No one found")
                color: Theme.secondaryText
            }
        }

        Repeater {
            model: share.people
            delegate: RowLayout {
                id: rowDelegate2
                required property var modelData
                Layout.fillWidth: true
                spacing: Theme.spacingL
                Icon { iconId: rowDelegate2.modelData.isGroup ? "shared" : "account"; color: Theme.secondaryText }
                Label {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    text: rowDelegate2.modelData.label
                    elide: Text.ElideRight
                }
                Label {
                    //: Noun: a group of users an album is shared with (not "to group")
                    text: rowDelegate2.modelData.isGroup ? qsTr("Group") : ""
                    color: Theme.secondaryText
                    font: Theme.smallFont
                }
                IconToolButton {
                    iconId: "close"
                    icon.width: 16
                    icon.height: 16
                    display: AbstractButton.IconOnly
                    text: qsTr("Remove %1").arg(rowDelegate2.modelData.label)
                    ToolTip.visible: hovered || visualFocus
                    ToolTip.delay: 600
                    ToolTip.text: text
                    onClicked: {
                        removeDialog.person = rowDelegate2.modelData
                        removeDialog.open()
                    }
                }
            }
        }
        Label {
            visible: share.people.length === 0
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: qsTr("Only you can see this album.")
            color: Theme.secondaryText
        }

        Rectangle { Layout.fillWidth: true; Layout.topMargin: Theme.spacingXs; implicitHeight: 1; color: Theme.separator }

        // MARK: Public link
        RowLayout {
            Layout.fillWidth: true
            Label {
                Layout.fillWidth: true
                text: qsTr("Public link")
                font: Theme.sectionFont
            }
            Switch {
                id: linkSwitch
                checked: share.hasLink
                onToggled: {
                    if (checked) {
                        share.createLink()
                        checked = Qt.binding(() => share.hasLink)
                    } else {
                        linkRemoveDialog.open()
                    }
                }
                Accessible.name: qsTr("Share with a public link")
            }
        }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: Theme.secondaryText
            text: share.hasLink ? qsTr("Anyone with the link can see the photos of this album, without an account.")
                                : qsTr("Create a link to let anyone see this album, without an account.")
        }
        RowLayout {
            Layout.fillWidth: true
            visible: share.hasLink
            TextField {
                id: linkField
                Layout.fillWidth: true
                readOnly: true
                text: share.linkUrl.length > 0 ? share.linkUrl : qsTr("Creating link…")
                enabled: share.linkUrl.length > 0
                selectByMouse: true
                onTextChanged: cursorPosition = 0
            }
            IconButton {
                text: qsTr("Copy Link")
                iconId: "copy"
                enabled: share.linkUrl.length > 0
                onClicked: {
                    App.copyText(share.linkUrl)
                    Notifier.showMessage(qsTr("The link was copied."))
                }
            }
        }

        Label {
            Layout.fillWidth: true
            Layout.topMargin: Theme.spacingXs
            wrapMode: Text.Wrap
            font: Theme.smallFont
            color: Theme.tertiaryText
            text: share.pending ? qsTr("Saving…")
                                : qsTr("Albums are shared with people and groups of your Nextcloud and with one public link.")
        }
    }

    function addSharee(sharee) {
        share.add(sharee)
        searchField.text = ""
        searchField.forceActiveFocus()
    }

    Dialog {
        id: removeDialog
        property var person: ({})
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: qsTr("Remove %1?").arg(person.label || "")
        standardButtons: Dialog.Cancel | Dialog.Ok
        Label {
            width: 360
            wrapMode: Text.Wrap
            text: removeDialog.person.isGroup
                  ? qsTr("The members of this group no longer see the album, and the photos they added leave it.")
                  : qsTr("They no longer see the album, and the photos they added leave it.")
        }
        Component.onCompleted: {
            const ok = standardButton(Dialog.Ok)
            if (ok)
                ok.text = qsTr("Remove")
        }
        onAccepted: share.remove(person.type, person.id)
    }

    Dialog {
        id: linkRemoveDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: qsTr("Remove the public link?")
        standardButtons: Dialog.Cancel | Dialog.Ok
        Label {
            width: 360
            wrapMode: Text.Wrap
            text: qsTr("The link stops working for everyone who has it. A new link is a different one.")
        }
        Component.onCompleted: {
            const ok = standardButton(Dialog.Ok)
            if (ok)
                ok.text = qsTr("Remove Link")
        }
        onAccepted: {
            share.removeLink()
            linkSwitch.checked = Qt.binding(() => share.hasLink)
        }
        onRejected: linkSwitch.checked = Qt.binding(() => share.hasLink)
    }
}
