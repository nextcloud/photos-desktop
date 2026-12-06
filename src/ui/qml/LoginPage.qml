// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// Login (SPEC §5.1): the server address, then Login Flow v2 in the default browser. Offers the accounts of the
/// Nextcloud desktop client and accepts pasted login links.
Pane {
    id: page

    property bool compact: false
    signal done()

    padding: 0
    background: Rectangle {
        color: Theme.contentBackground
        // A quiet gradient in Nextcloud blue behind the first screen.
        gradient: page.compact ? null : backgroundGradient
        Gradient {
            id: backgroundGradient
            GradientStop { position: 0; color: Theme.dark ? "#0b2a3d" : "#e6f3fb" }
            GradientStop { position: 1; color: Theme.contentBackground }
        }
    }

    Connections {
        target: App
        function onLoginSucceeded() { page.done() }
    }

    readonly property int loginState: App.loginState

    ColumnLayout {
        anchors.centerIn: parent
        width: Math.min(parent.width - 64, 420)
        spacing: Theme.spacingXxl

        Image {
            Layout.alignment: Qt.AlignHCenter
            source: "qrc:/qt/qml/Nextcloud/Photos/icons/app-icon.svg"
            sourceSize: Qt.size(page.compact ? 72 : 96, page.compact ? 72 : 96)
        }
        Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            text: page.compact ? qsTr("Add an Account") : qsTr("Welcome to Nextcloud Photos")
            font: Theme.headingFont
            wrapMode: Text.Wrap
        }
        Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            visible: page.loginState !== App.LoginWaiting
            text: qsTr("Your photos and videos, from your own Nextcloud.")
            color: Theme.secondaryText
            wrapMode: Text.Wrap
        }

        // Address
        ColumnLayout {
            Layout.fillWidth: true
            spacing: Theme.spacingL
            visible: page.loginState !== App.LoginWaiting && page.loginState !== App.LoginCertificate && page.loginState !== App.LoginInsecure
            Label { text: qsTr("Server address") }
            TextField {
                id: address
                Layout.fillWidth: true
                placeholderText: qsTr("cloud.example.com")
                Accessible.name: qsTr("Server address")
                inputMethodHints: Qt.ImhUrlCharactersOnly | Qt.ImhNoAutoUppercase
                // core-finish: the organisation's server is fixed (policy serverUrl).
                text: App.policy.serverUrl || ""
                readOnly: (App.policy.serverUrl || "").length > 0
                enabled: page.loginState !== App.LoginChecking && page.loginState !== App.LoginFinishing
                focus: true
                onAccepted: connect()
                function connect() {
                    if (text.startsWith("nc://"))
                        App.loginWithLink(text)
                    else
                        App.startLogin(text)
                }
            }
            Button {
                Layout.fillWidth: true
                text: page.loginState === App.LoginChecking || page.loginState === App.LoginFinishing ? qsTr("Connecting…") : qsTr("Log In")
                // Disabled: a plain button, not the accent fill with a dim label (the native styles keep the fill).
                highlighted: enabled
                enabled: address.text.trim().length > 0 && page.loginState !== App.LoginChecking && page.loginState !== App.LoginFinishing
                onClicked: address.connect()
            }
            Label {
                Layout.fillWidth: true
                visible: page.loginState === App.LoginFailed && App.loginError.length > 0
                textFormat: Text.PlainText
                text: App.loginError
                color: Theme.danger
                wrapMode: Text.Wrap
            }

            // Accounts the Nextcloud desktop client knows (SPEC §5.6).
            Label {
                Layout.topMargin: Theme.spacingM
                visible: App.desktopClientAccounts.length > 0
                text: qsTr("From the Nextcloud desktop client")
                font: Theme.captionFont
                color: Theme.secondaryText
            }
            Repeater {
                model: App.desktopClientAccounts
                delegate: ItemDelegate {
                    required property var modelData
                    Layout.fillWidth: true
                    text: modelData.displayName + " – " + modelData.server.replace(/^https?:\/\//, "")
                    icon.name: Theme.iconName("account")
                    icon.source: Theme.iconSource("account")
                    onClicked: {
                        address.text = modelData.server
                        App.startLogin(modelData.server)
                    }
                }
            }

            // share-offline: a public album needs no account (SPEC §7.6).
            IconButton {
                Layout.topMargin: Theme.spacingM
                flat: true
                text: qsTr("Open a Public Album Link…")
                iconId: "link"
                onClicked: Commands.all.openPublicLink.trigger()
            }
        }

        // Waiting for the browser
        ColumnLayout {
            Layout.fillWidth: true
            spacing: Theme.spacingXl
            visible: page.loginState === App.LoginWaiting
            BusyIndicator {
                Layout.alignment: Qt.AlignHCenter
                running: parent.visible
            }
            Label {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                text: qsTr("Continue in your web browser. Log in there and grant access; this window goes on by itself.")
            }
            RowLayout {
                Layout.alignment: Qt.AlignHCenter
                spacing: Theme.spacingM
                Button {
                    text: qsTr("Open Browser Again")
                    onClicked: App.openLoginUrl()
                }
                Button {
                    text: qsTr("Copy Link")
                    onClicked: App.copyLoginUrl()
                }
            }
            Button {
                Layout.alignment: Qt.AlignHCenter
                flat: true
                text: qsTr("Cancel")
                onClicked: App.cancelLogin()
            }
        }

        // An http address: the connection is not encrypted.
        ColumnLayout {
            Layout.fillWidth: true
            spacing: Theme.spacingM
            visible: page.loginState === App.LoginInsecure
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                font.weight: Font.DemiBold
                textFormat: Text.PlainText
                text: qsTr("The connection to %1 is not encrypted.").arg(App.insecureServer)
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: Theme.secondaryText
                text: qsTr("Your password and your photos would travel unprotected; anyone on the network can read and change them. Use an https:// address if your server has one.")
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Button { text: qsTr("Cancel"); highlighted: true; onClicked: App.cancelLogin() }
                Button { text: qsTr("Connect Without Encryption"); onClicked: App.acceptInsecureServer() }
            }
        }

        // An untrusted certificate (SPEC §5.1.4); a changed one gets a stronger warning and both fingerprints.
        ColumnLayout {
            Layout.fillWidth: true
            spacing: Theme.spacingM
            visible: page.loginState === App.LoginCertificate
            readonly property bool changed: !!App.pendingCertificate.changed
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                font.weight: Font.DemiBold
                color: parent.changed ? Theme.danger : Theme.text
                textFormat: Text.PlainText
                text: parent.changed
                      ? qsTr("The certificate of %1 has changed.").arg(App.pendingCertificate.host || "")
                      : qsTr("The certificate of %1 is not trusted.").arg(App.pendingCertificate.host || "")
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: Theme.secondaryText
                text: parent.changed
                      ? qsTr("This server presents a different certificate than the one you trusted before. Someone may be intercepting the connection. Only trust the new certificate if your administrator told you it was replaced and the fingerprint matches.")
                      : qsTr("Only trust it if you know it belongs to your server (for example, a self-signed certificate of your own).")
            }
            GridLayout {
                columns: 2
                columnSpacing: Theme.spacingXl
                Label { text: qsTr("Issued to"); color: Theme.secondaryText }
                Label { textFormat: Text.PlainText; text: App.pendingCertificate.subject || ""; Layout.fillWidth: true; elide: Text.ElideRight }
                Label { text: qsTr("Issued by"); color: Theme.secondaryText }
                Label { textFormat: Text.PlainText; text: App.pendingCertificate.issuer || ""; Layout.fillWidth: true; elide: Text.ElideRight }
                //: Label before a certificate's expiry date
                Label { text: qsTr("Expires"); color: Theme.secondaryText }
                Label { textFormat: Text.PlainText; text: App.pendingCertificate.expires || "" }
                Label {
                    text: App.pendingCertificate.changed ? qsTr("New SHA-256") : qsTr("SHA-256")
                    color: Theme.secondaryText
                    Layout.alignment: Qt.AlignTop
                }
                Label {
                    textFormat: Text.PlainText
                    // server-verify: lines break between the byte pairs, never inside one.
                    text: (App.pendingCertificate.fingerprint || "").replace(/:/g, ":\u200B")
                    Layout.fillWidth: true
                    wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                    font.family: "monospace"
                    font.pixelSize: Theme.fontSize(11)
                }
                Label {
                    visible: !!App.pendingCertificate.changed
                    text: qsTr("Trusted before")
                    color: Theme.secondaryText
                    Layout.alignment: Qt.AlignTop
                }
                Label {
                    visible: !!App.pendingCertificate.changed
                    textFormat: Text.PlainText
                    text: (App.pendingCertificate.previousFingerprint || "").replace(/:/g, ":\u200B")
                    Layout.fillWidth: true
                    wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                    font.family: "monospace"
                    font.pixelSize: Theme.fontSize(11)
                }
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Button { text: qsTr("Cancel"); highlighted: !!App.pendingCertificate.changed; onClicked: App.cancelLogin() }
                Button {
                    text: App.pendingCertificate.changed ? qsTr("Trust New Certificate") : qsTr("Trust Certificate")
                    onClicked: App.trustPendingCertificate()
                }
            }
        }

        Button {
            Layout.alignment: Qt.AlignHCenter
            visible: page.compact
            flat: true
            text: qsTr("Close")
            onClicked: { App.cancelLogin(); page.done() }
        }
    }

    Label {
        textFormat: Text.PlainText
        anchors.bottom: parent.bottom
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottomMargin: Theme.spacingXxl
        visible: !page.compact
        text: qsTr("Version %1").arg(App.version)
        color: Theme.tertiaryText
        font: Theme.smallFont
    }
}
