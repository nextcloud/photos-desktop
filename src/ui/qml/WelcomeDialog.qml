// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// The first minutes with a new account: what the app does on its own, and the few choices worth making now — backup,
/// the desktop client's folders, space on this computer — plus the server apps that switch on more. Shown once per
/// account after its login (AppModel sets `welcome/<account>`); everything here stays reachable in Settings.
Dialog {
    id: dialog

    modal: true
    title: qsTr("Welcome to Nextcloud Photos")
    padding: 20
    width: Math.min(560, (parent ? parent.width : 560) - 48)
    standardButtons: Dialog.NoButton

    readonly property var features: App.session ? App.session.features : ({})
    /// The server's capabilities were read (before, every optional app would look missing). The version is "0.0.0"
    /// until then.
    readonly property bool featuresKnown: !!features.serverVersion && features.serverVersion !== "0.0.0"
    // The optional server apps, and what each adds (README › Requirements).
    readonly property var missingApps: {
        const list = []
        if (features.recognize !== true)
            list.push(qsTr("Recognize: People and faces"))
        if (features.systemtags !== true)
            list.push(qsTr("Tags"))
        if (features.trashbin !== true)
            list.push(qsTr("Trash bin: Recently Deleted"))
        if (features.notifications !== true)
            list.push(qsTr("Notifications"))
        return list
    }

    /// Opens the welcome when the account is new; called once the main view is up.
    function showIfNew() {
        if (App.session && App.takeWelcome(App.session.accountId))
            open()
    }

    ColumnLayout {
        width: parent.width
        spacing: 14

        Label {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: qsTr("Your photos and videos in %1 are being indexed on this computer, so the library opens and scrolls without waiting for the server — also offline. New photos show up in Recently Added.")
                  .arg(App.session ? (App.session.features.sourceFolders || ["/Photos"]).join(", ") : "/Photos")
        }

        Step {
            iconId: "upload"
            title: qsTr("Back up this computer")
            text: Backup.enabled ? qsTr("Backup is on.")
                                 : qsTr("Upload new photos from folders you choose, such as your Pictures folder or a camera's. Photos already on your Nextcloud are never uploaded twice.")
            action: Backup.enabled ? "" : qsTr("Set Up Backup…")
            onTriggered: { dialog.close(); Navigator.openSettingsPage("backup") }
        }
        Step {
            visible: App.session && App.session.desktopClientFolders.length > 0
            iconId: "sync"
            title: qsTr("Nextcloud desktop client found")
            text: App.session && App.session.desktopClientFolders.length > 0
                  ? qsTr("Photos in %1 are synced by the desktop client: the app uses them from there and never uploads them again.")
                    .arg(App.session.desktopClientFolders.join(", "))
                  : ""
        }
        Step {
            iconId: "available-offline"
            title: qsTr("Space on this computer")
            text: qsTr("Previews are kept up to a size that fits this computer. Make albums or places available offline from their menu, or let smart offline keep the photos you are likely to open next.")
            action: qsTr("Storage Settings…")
            onTriggered: { dialog.close(); Navigator.openSettingsPage("storage") }
        }
        Step {
            visible: dialog.featuresKnown && dialog.missingApps.length > 0
            iconId: "info"
            title: qsTr("More with your server")
            text: qsTr("These apps are not on your Nextcloud yet; your administrator can add them: %1.").arg(dialog.missingApps.join(", "))
        }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: Theme.secondaryText
            font: Theme.smallFont
            text: qsTr("Tip: Ctrl+K opens the command palette — jump to any album, place or person, or run any command.")
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: Theme.spacingS
            Item { Layout.fillWidth: true }
            Button {
                text: qsTr("Get Started")
                highlighted: true
                onClicked: dialog.close()
                Component.onCompleted: forceActiveFocus()
            }
        }
    }

    component Step: RowLayout {
        id: step
        property string iconId
        property string title
        property string text
        property string action
        signal triggered()
        Layout.fillWidth: true
        spacing: Theme.spacingXl
        Icon {
            Layout.alignment: Qt.AlignTop
            Layout.topMargin: 2
            iconId: step.iconId
            size: 22
            color: Theme.accent
        }
        ColumnLayout {
            Layout.fillWidth: true
            spacing: Theme.spacingXs
            Label {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                text: step.title
                font: Theme.sectionFont
                wrapMode: Text.Wrap
            }
            Label {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                text: step.text
                color: Theme.secondaryText
                wrapMode: Text.Wrap
            }
            Button {
                visible: step.action.length > 0
                text: step.action
                onClicked: step.triggered()
            }
        }
    }
}
