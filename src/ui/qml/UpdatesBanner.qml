// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// "Update available" (SPEC §2): a small card in the window's corner that stays until it is dismissed for this
/// version or the update runs. "Details…" opens Settings › About.
Rectangle {
    id: banner

    signal detailsRequested()

    property string dismissedVersion: ""

    readonly property bool shown: Updates.supported && Updates.availableVersion.length > 0
                                  && (Updates.state === "available" || Updates.state === "waiting")
                                  && dismissedVersion !== Updates.availableVersion

    width: Math.min(row.implicitWidth + 28, (parent ? parent.width : 600) - 48)
    height: row.implicitHeight + 20
    radius: Theme.isGnome ? 12 : Theme.cardRadius
    color: Theme.contentBackground
    border.color: Theme.separator
    border.width: 1
    opacity: shown ? 1 : 0
    visible: opacity > 0
    Behavior on opacity { NumberAnimation { duration: Motion.fade } }

    RowLayout {
        id: row
        anchors.centerIn: parent
        spacing: Theme.spacingL
        Icon {
            iconId: "download"
            color: Theme.accent
        }
        ColumnLayout {
            spacing: 0
            Label {
                text: qsTr("Update available")
                font.bold: true
            }
            Label {
                textFormat: Text.PlainText
                text: Updates.state === "waiting"
                      ? qsTr("Version %1 is installed after the uploads.").arg(Updates.availableVersion)
                      : qsTr("Nextcloud Photos %1 is ready to download.").arg(Updates.availableVersion)
                color: Theme.secondaryText
                font: Theme.smallFont
            }
        }
        Button {
            text: qsTr("Details…")
            onClicked: banner.detailsRequested()
        }
        HeaderButton {
            iconId: "close"
            text: qsTr("Dismiss")
            onClicked: banner.dismissedVersion = Updates.availableVersion
        }
    }
}
