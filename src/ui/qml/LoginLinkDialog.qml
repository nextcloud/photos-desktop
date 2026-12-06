// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// A login link (`nc://login/…`, pasted, handed over or from the command line; SPEC §5.1): the server and the user are
/// shown before anything is sent to the server. After "Log In" it stays to show progress and errors until the account
/// opens (the login page is not on screen when an account is open already).
Dialog {
    id: dialog

    // The user confirmed and the login runs.
    property bool following: false
    readonly property int loginState: App.loginState
    readonly property bool busy: loginState === App.LoginChecking || loginState === App.LoginFinishing

    modal: true
    width: Math.min(480, (parent ? parent.width : 520) - 40)
    closePolicy: Popup.CloseOnEscape
    title: qsTr("Log In with a Link")

    property int previousState: App.LoginIdle
    onLoginStateChanged: {
        const confirmed = previousState === App.LoginConfirmLink && loginState === App.LoginChecking
        previousState = loginState
        if (loginState === App.LoginConfirmLink) {
            following = false
            if (AppLock.locked) {
                App.cancelLogin()
                return
            }
            open()
        } else if (confirmed) {
            following = true
        } else if (!following && visible) {
            close()
        }
    }
    onRejected: {
        if (loginState === App.LoginConfirmLink || busy)
            App.cancelLogin()
        following = false
    }

    Connections {
        target: App
        function onLoginSucceeded() {
            dialog.following = false
            dialog.close()
        }
    }
    Connections {
        target: AppLock
        function onLockedChanged() {
            if (AppLock.locked && dialog.visible) {
                App.cancelLogin()
                dialog.following = false
                dialog.close()
            }
        }
    }

    ColumnLayout {
        width: dialog.availableWidth
        spacing: Theme.spacingL

        Label {
            Layout.fillWidth: true
            visible: dialog.loginState === App.LoginConfirmLink
            wrapMode: Text.Wrap
            text: qsTr("A login link wants to add this account to Nextcloud Photos. Only continue if you opened the link yourself and trust the server.")
        }
        GridLayout {
            Layout.fillWidth: true
            visible: dialog.loginState === App.LoginConfirmLink
            columns: 2
            columnSpacing: Theme.spacingXl
            rowSpacing: Theme.spacingXs
            Label { text: qsTr("Server"); color: Theme.secondaryText }
            Label {
                Layout.fillWidth: true
                textFormat: Text.PlainText
                text: App.pendingLink.server || ""
                font.weight: Font.DemiBold
                elide: Text.ElideMiddle
            }
            Label { text: qsTr("User"); color: Theme.secondaryText }
            Label {
                Layout.fillWidth: true
                textFormat: Text.PlainText
                text: App.pendingLink.user || ""
                font.weight: Font.DemiBold
                elide: Text.ElideRight
            }
        }
        Label {
            Layout.fillWidth: true
            visible: dialog.loginState === App.LoginConfirmLink && !!App.pendingLink.insecure
            wrapMode: Text.Wrap
            color: Theme.danger
            text: qsTr("The connection to this server is not encrypted: your password and your photos would travel unprotected, and anyone on the network can read and change them.")
        }

        RowLayout {
            Layout.fillWidth: true
            visible: dialog.following && dialog.busy
            spacing: Theme.spacingM
            BusyIndicator { running: parent.visible; implicitWidth: 24; implicitHeight: 24 }
            Label { Layout.fillWidth: true; text: qsTr("Connecting…"); wrapMode: Text.Wrap }
        }
        Label {
            Layout.fillWidth: true
            visible: dialog.following && dialog.loginState === App.LoginFailed
            textFormat: Text.PlainText
            text: App.loginError
            color: Theme.danger
            wrapMode: Text.Wrap
        }
    }

    footer: DialogButtonBox {
        Button {
            text: dialog.loginState === App.LoginConfirmLink || dialog.busy ? qsTr("Cancel") : qsTr("Close")
            DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
        }
        Button {
            visible: dialog.loginState === App.LoginConfirmLink
            text: App.pendingLink.insecure ? qsTr("Log In Without Encryption") : qsTr("Log In")
            highlighted: !App.pendingLink.insecure
            DialogButtonBox.buttonRole: DialogButtonBox.ApplyRole
            onClicked: App.confirmLinkLogin()
        }
    }
}
