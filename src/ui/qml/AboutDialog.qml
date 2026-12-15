// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos.Core

Dialog {
    id: dialog
    modal: true
    title: qsTr("About Nextcloud Photos")
    standardButtons: Dialog.Close
    contentWidth: 380 // linux-polish: not the one-line width of the wrapped text (the column sat off-centre)

    ColumnLayout {
        spacing: Theme.spacingL
        width: 380
        Image {
            Layout.alignment: Qt.AlignHCenter
            source: "qrc:/qt/qml/Nextcloud/Photos/icons/app-icon.svg"
            sourceSize: Qt.size(80, 80)
        }
        Label {
            Layout.alignment: Qt.AlignHCenter
            text: qsTr("Nextcloud Photos")
            font: Theme.headingFont
        }
        Label {
            textFormat: Text.PlainText
            Layout.alignment: Qt.AlignHCenter
            text: qsTr("Version %1").arg(App.version)
            color: Theme.secondaryText
        }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            horizontalAlignment: Text.AlignHCenter
            text: qsTr("Your photos and videos, from your own Nextcloud. Free software under the GNU General Public License, version 2 or later.")
        }
        Label {
            Layout.alignment: Qt.AlignHCenter
            textFormat: Text.RichText // fixed links
            text: qsTr("<a href=\"%1\">Source code</a> · <a href=\"%2\">Privacy</a>")
                  .arg("https://github.com/nextcloud/photos-desktop").arg("https://nextcloud.com/privacy")
            onLinkActivated: link => Qt.openUrlExternally(link)
            HoverHandler { cursorShape: Qt.PointingHandCursor }
        }
        Label {
            Layout.alignment: Qt.AlignHCenter
            text: "© 2026 Nextcloud GmbH and Nextcloud contributors"
            color: Theme.tertiaryText
            font: Theme.smallFont
        }
    }
}
