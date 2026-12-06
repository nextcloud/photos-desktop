// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos

/// "Open Public Link…" (SPEC §4.8, Apple SH-6): the link of a public album, and where it leads, before anything loads.
Dialog {
    id: dialog

    property string link: ""
    readonly property var parsed: Links.parsePublicLink(field.text)
    signal openRequested(string link)

    modal: true
    title: qsTr("Open Public Link")
    standardButtons: Dialog.Cancel | Dialog.Open

    onAboutToShow: {
        // A link handed over (deep link, command line) or one on the clipboard.
        let text = link
        if (text.length === 0) {
            const clip = Links.clipboardText()
            if (Links.parsePublicLink(clip).valid)
                text = clip
        }
        field.text = text
        link = ""
    }
    onOpened: {
        field.forceActiveFocus()
        field.selectAll()
    }

    ColumnLayout {
        width: 440
        spacing: Theme.spacingL
        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: qsTr("Paste the link of a shared album. It opens without an account, read-only.")
        }
        TextField {
            id: field
            Layout.fillWidth: true
            placeholderText: "https://cloud.example.com/index.php/apps/photos/public/…"
            Accessible.name: qsTr("Link of the shared album")
            selectByMouse: true
            onAccepted: if (dialog.parsed.valid) dialog.accept()
        }
        GridLayout {
            Layout.fillWidth: true
            visible: dialog.parsed.valid
            columns: 2
            columnSpacing: Theme.spacingXl
            rowSpacing: Theme.spacingXs
            Label { text: qsTr("Server"); color: Theme.secondaryText }
            Label {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                text: dialog.parsed.host || ""
                font.weight: Font.DemiBold
                elide: Text.ElideMiddle
            }
            //: Label before the name of the server a link opens ("Opens: cloud.example.com")
            Label { text: qsTr("Opens"); color: Theme.secondaryText }
            Label {
                Layout.fillWidth: true
                text: qsTr("A public album, in a window of its own")
                elide: Text.ElideRight
            }
        }
        Label {
            Layout.fillWidth: true
            visible: field.text.trim().length > 0 && !dialog.parsed.valid
            wrapMode: Text.Wrap
            color: Theme.secondaryText
            text: qsTr("This is not a link to a public album. Album links look like …/apps/photos/public/…")
        }
        Label {
            Layout.fillWidth: true
            visible: dialog.parsed.valid && String(dialog.parsed.serverUrl).startsWith("http:")
            wrapMode: Text.Wrap
            font: Theme.smallFont
            color: Theme.secondaryText
            text: qsTr("This link does not use an encrypted connection (http).")
        }
    }

    Component.onCompleted: {
        const open = standardButton(Dialog.Open)
        if (open)
            open.enabled = Qt.binding(() => dialog.parsed.valid)
    }
    onAccepted: if (parsed.valid) openRequested(parsed.link)
}
