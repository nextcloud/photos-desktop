// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// "Add from Phone…" (SPEC-2026-11-27 §8.9): a QR code of a temporary upload-only link. Photos sent from the phone's browser land
/// in "From phone/<date>" of the upload folder and, from an album, in the album. Closing deletes the link.
Dialog {
    id: dialog

    property string albumId: ""
    property string albumTitle: ""
    readonly property alias controller: phoneController

    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    width: Math.min(520, parent ? parent.width - 48 : 520)
    title: qsTr("Add from Phone")
    standardButtons: Dialog.Close

    PhoneUploadController {
        id: phoneController
        session: App.session
        albumId: dialog.albumId
    }

    onOpened: phoneController.start()
    onClosed: phoneController.stop()

    ColumnLayout {
        anchors.fill: parent
        spacing: Theme.spacingXl

        Label {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: dialog.albumId.length > 0
                  ? qsTr("Scan the code with your phone's camera and choose photos in the page that opens. They are added to “%1”.").arg(dialog.albumTitle)
                  : qsTr("Scan the code with your phone's camera and choose photos in the page that opens. They are added to your library.")
        }

        Rectangle {
            Layout.alignment: Qt.AlignHCenter
            Layout.preferredWidth: 240
            Layout.preferredHeight: 240
            radius: Theme.cardRadius
            color: "white"
            border.width: 1
            border.color: Theme.separator
            Image {
                anchors.fill: parent
                anchors.margins: Theme.spacingXs
                visible: phoneController.state === "ready"
                source: phoneController.qrSource
                fillMode: Image.PreserveAspectFit
                smooth: false
                Accessible.name: qsTr("QR code of the upload link")
            }
            BusyIndicator {
                anchors.centerIn: parent
                running: phoneController.state === "creating"
                visible: running
            }
            Icon {
                anchors.centerIn: parent
                visible: phoneController.state === "failed"
                iconId: "offline"
                size: 48
                color: Theme.tertiaryText
            }
        }

        Label {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            visible: phoneController.state === "failed"
            wrapMode: Text.Wrap
            horizontalAlignment: Text.AlignHCenter
            color: Theme.danger
            text: phoneController.error
        }

        RowLayout {
            Layout.fillWidth: true
            visible: phoneController.state === "ready"
            spacing: Theme.spacingM
            TextField {
                Layout.fillWidth: true
                readOnly: true
                selectByMouse: true
                text: phoneController.url
            }
            Button {
                text: qsTr("Copy Link")
                onClicked: {
                    App.copyText(phoneController.url)
                    Notifier.showMessage(qsTr("Link copied"))
                }
            }
        }

        Label {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            visible: phoneController.state === "ready"
            wrapMode: Text.Wrap
            color: Theme.secondaryText
            font: Theme.smallFont
            //: %1 is a whole sentence that says when the link ends, such as "The link works until 18:30."
            text: phoneController.expiresText.length > 0
                  ? qsTr("%1 Anyone with the link can upload, nobody can see or download what is there.").arg(phoneController.expiresText)
                  : qsTr("Anyone with the link can upload, nobody can see or download what is there.")
        }

        RowLayout {
            Layout.fillWidth: true
            visible: phoneController.state === "ready"
            spacing: Theme.spacingM
            BusyIndicator {
                implicitWidth: 20
                implicitHeight: 20
                padding: 0 // linux-pass: Fusion's 6 px padding left an invisible 8 px spinner
                running: phoneController.arrivals === 0
                visible: running
            }
            Icon {
                visible: phoneController.arrivals > 0
                iconId: "check"
                size: 18
                color: Theme.accent
            }
            Label {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: phoneController.arrivals === 0 ? qsTr("Waiting for photos…")
                                                : qsTr("%n photo(s) arrived", "", phoneController.arrivals)
                                                  + (phoneController.lastArrival.length > 0 ? " · " + phoneController.lastArrival : "")
            }
        }

        Button {
            Layout.alignment: Qt.AlignHCenter
            visible: phoneController.state === "failed"
            text: qsTr("Try Again")
            onClicked: phoneController.start()
        }
    }
}
