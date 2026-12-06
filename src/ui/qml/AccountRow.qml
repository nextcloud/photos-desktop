// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// The account at the bottom of the sidebar (Apple §19.1): initials, name, server; a menu with the accounts.
ItemDelegate {
    id: row
    implicitHeight: 56
    hoverEnabled: true
    onClicked: menu.popup(row, 8, -menu.implicitHeight - 4)
    // d8-quality: a menu button named after the account, as the screen reader says it.
    Accessible.role: Accessible.ButtonMenu
    focusPolicy: Qt.StrongFocus
    Accessible.name: App.session ? qsTr("Account: %1 on %2").arg(App.session.displayName).arg(App.session.host)
                                 : qsTr("Account")

    background: Rectangle {
        color: row.hovered || row.down ? Qt.rgba(Theme.text.r, Theme.text.g, Theme.text.b, 0.05) : "transparent"
    }

    contentItem: RowLayout {
        spacing: Theme.spacingL
        Item { implicitWidth: 4 }
        Rectangle {
            implicitWidth: 32
            implicitHeight: 32
            radius: 16
            color: Theme.accentFill // d8-quality: contrast of the initials
            Label {
                textFormat: Text.PlainText
                anchors.centerIn: parent
                text: App.session ? App.session.initials : "?"
                color: Theme.textOnAccent
                font.weight: Font.DemiBold
                font.pixelSize: 13
            }
            Rectangle {
                visible: !!App.session && App.session.signedOut
                width: 10; height: 10; radius: height / 2
                color: Theme.danger
                border.color: Theme.sidebarBackground
                border.width: 2
                anchors.right: parent.right
                anchors.bottom: parent.bottom
            }
        }
        ColumnLayout {
            spacing: 0
            Layout.fillWidth: true
            Label {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                text: App.session ? App.session.displayName : ""
                elide: Text.ElideRight
                font.weight: Font.DemiBold
            }
            Label {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                text: App.session ? (App.session.signedOut ? qsTr("Signed out – sign in again") : App.session.host) : ""
                elide: Text.ElideMiddle
                color: App.session && App.session.signedOut ? Theme.danger : Theme.secondaryText
                font: Theme.smallFont
            }
        }
        Icon {
            iconId: "more"
            size: 14
            color: Theme.secondaryText
        }
        Item { implicitWidth: 4 }
    }

    Menu {
        id: menu
        Repeater {
            model: App.accounts
            delegate: MenuItem {
                required property var modelData
                text: modelData.displayName + " – " + modelData.host
                checkable: true
                checked: modelData.current
                onTriggered: if (!modelData.current) App.switchAccount(modelData.id)
            }
        }
        MenuSeparator {}
        MenuItem {
            text: qsTr("Add Account…")
            visible: App.canAddAccount // core-finish: policy disable_multiaccount
            height: visible ? implicitHeight : 0
            onTriggered: addAccountDialog.open()
        }
        MenuItem {
            text: qsTr("Sign In Again…")
            visible: !!App.session && App.session.signedOut
            height: visible ? implicitHeight : 0
            onTriggered: addAccountDialog.open()
        }
        MenuItem { action: Commands.all.settings }
        MenuSeparator {}
        MenuItem {
            text: qsTr("Remove Account…")
            onTriggered: removeDialog.open()
        }
    }

    Dialog {
        id: removeDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: qsTr("Remove this account from this computer?")
        standardButtons: Dialog.Cancel | Dialog.Ok
        Label {
            width: 380
            wrapMode: Text.Wrap
            text: qsTr("The photos stay on your Nextcloud. This computer forgets the account, its offline files and caches, and the app's password is revoked.")
        }
        Component.onCompleted: {
            const ok = standardButton(Dialog.Ok)
            if (ok)
                ok.text = qsTr("Remove")
        }
        onAccepted: App.removeAccount(App.session.accountId)
    }

    Popup {
        id: addAccountDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: Math.min(560, parent.width - 80)
        height: Math.min(640, parent.height - 80)
        padding: 0
        LoginPage {
            anchors.fill: parent
            compact: true
            onDone: addAccountDialog.close()
        }
    }
}
