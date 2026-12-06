// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// Settings › About (SPEC §2): the version, how this copy is updated and, for MSI and AppImage builds, the update
/// check: "Check for Updates", "Download and Install" (MSI; waits for uploads and the backup), the release page.
ColumnLayout {
    id: page
    spacing: Theme.spacingL

    readonly property bool transfersRunning: Uploads.running || Backup.running || Backup.importRunning
    readonly property bool busy: Updates.state === "checking" || Updates.state === "downloading"
                                 || Updates.state === "waiting" || Updates.state === "installing"

    Label {
        text: qsTr("About")
        font: Theme.headingFont
    }

    RowLayout {
        spacing: 14
        Image {
            source: "qrc:/qt/qml/Nextcloud/Photos/icons/app-icon.svg"
            sourceSize: Qt.size(64, 64)
            Layout.preferredWidth: 64
            Layout.preferredHeight: 64
        }
        ColumnLayout {
            spacing: 2
            Label {
                text: qsTr("Nextcloud Photos")
                font: Theme.sectionFont
            }
            Label {
                textFormat: Text.PlainText
                text: qsTr("Version %1").arg(Updates.currentVersion)
                color: Theme.secondaryText
            }
        }
    }

    Label {
        textFormat: Text.PlainText
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        color: Theme.secondaryText
        text: Updates.packageText
    }

    // The update check (MSI and AppImage only).
    Label {
        Layout.topMargin: Theme.spacingM
        visible: Updates.supported
        text: qsTr("Updates")
        font: Theme.sectionFont
    }
    Label {
        textFormat: Text.PlainText
        Layout.fillWidth: true
        visible: Updates.supported && text.length > 0
        wrapMode: Text.Wrap
        text: Updates.statusText
        color: Updates.state === "failed" ? Theme.danger : Theme.text
    }
    ProgressBar {
        Layout.fillWidth: true
        visible: Updates.state === "downloading"
        value: Updates.progress
    }
    Label {
        Layout.fillWidth: true
        visible: Updates.supported && Updates.canInstall && page.transfersRunning
        wrapMode: Text.Wrap
        color: Theme.secondaryText
        font: Theme.smallFont
        text: qsTr("Uploads or the backup are running. The installer starts when they have finished.")
    }
    Label {
        textFormat: Text.PlainText
        Layout.fillWidth: true
        visible: text.length > 0
        wrapMode: Text.Wrap
        text: Updates.instructions
    }
    RowLayout {
        visible: Updates.supported
        spacing: Theme.spacingM
        Button {
            text: qsTr("Download and Install")
            visible: Updates.canInstall
            highlighted: true
            onClicked: Updates.downloadAndInstall()
        }
        Button {
            // Without a verified download (AppImage, or a build without the signing key) the page is where to get it.
            text: Updates.manualDownload ? qsTr("Open Download Page") : qsTr("Release Notes")
            visible: Updates.availableVersion.length > 0
            onClicked: Updates.openReleasePage()
        }
        Button {
            text: qsTr("Check for Updates")
            enabled: !page.busy
            onClicked: Updates.checkNow()
        }
    }
    Label {
        textFormat: Text.PlainText
        visible: Updates.supported && text.length > 0
        text: Updates.lastCheckText
        color: Theme.tertiaryText
        font: Theme.smallFont
    }
    // Portable folders: where new versions are.
    Button {
        visible: Updates.packageKind === "portable"
        text: qsTr("Open Download Page")
        onClicked: Updates.openReleasePage()
    }

    Label {
        Layout.topMargin: Theme.spacingM
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        text: qsTr("Your photos and videos, from your own Nextcloud. Free software under the GNU General Public License, version 2 or later.")
    }
    Label {
        textFormat: Text.RichText // fixed links
        text: qsTr("<a href=\"%1\">Source code</a> · <a href=\"%2\">Privacy</a>")
              .arg("https://github.com/nextcloud/photos-desktop").arg("https://nextcloud.com/privacy")
        onLinkActivated: link => Qt.openUrlExternally(link)
        HoverHandler { cursorShape: Qt.PointingHandCursor }
    }
    Label {
        text: "© 2026 Nextcloud GmbH and Nextcloud contributors"
        color: Theme.tertiaryText
        font: Theme.smallFont
    }
}
