// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// "Send as postcard…" (Apple §16.7.1, Apple §16.7.1): the card on the left (click turns it over), what it says on the
/// right. Send uploads both sides into /Postcards and makes a public link whose note is the message; then the card can
/// be e-mailed, its link copied, or the pictures saved.
Page {
    id: page
    readonly property var grid: null
    property var fileId: 0
    readonly property alias postcard: card

    background: Rectangle { color: Theme.contentBackground }

    PostcardModel {
        id: card
        session: App.session
        fileId: page.fileId
        onInfo: text => Notifier.showMessage(text)
        onFailed: message => Notifier.showMessage(message)
        onSavedTo: folder => Notifier.showMessage(qsTr("Saved the postcard in “%1”.").arg(folder.split("/").pop()), qsTr("Show in Folder"),
                                               () => Qt.openUrlExternally(App.fileUrl(folder)))
        onStateChanged: if (sent) flipper.flipped = true
    }

    function automation(argument) {
        const parts = argument.split(" ")
        const rest = parts.slice(1).join(" ")
        switch (parts[0]) {
        case "style": card.style = parts[1]; return card.style
        case "message": card.message = rest.replace(/\\n/g, "\n"); return String(card.message.length)
        case "to": card.recipient = rest; return card.recipient
        case "greeting": card.greeting = rest; return card.greeting
        case "stamp": card.stamp = parts[1]; return card.stamp
        case "flip": flipper.flipped = !flipper.flipped; return String(flipper.flipped)
        case "send": card.send(); return "sending"
        case "email": card.email(); return "composing"
        case "render": return String(card.renderToFiles(parts[1]))
        case "state": return JSON.stringify({ busy: card.busy, sent: card.sent, link: card.link, folder: card.folder,
                                              loading: card.loading, place: card.place, canAttach: card.canAttach })
        }
        return "unknown"
    }

    header: PageHeader {
        title: Theme.isMac ? qsTr("Send as Postcard") : qsTr("Postcard")
        subtitle: card.sent ? (card.link.length > 0 ? qsTr("Sent · link ready") : qsTr("Saved in %1").arg(card.folder))
                            : card.place.length > 0 ? card.place : ""
        showBack: page.StackView.view && page.StackView.view.depth > 1
        onBackClicked: page.StackView.view.pop()

        HeaderButton {
            text: qsTr("Turn Over")
            iconId: "rotate"
            onClicked: flipper.flipped = !flipper.flipped
        }
        HeaderButton {
            text: qsTr("Save Pictures…")
            iconId: "download"
            enabled: !card.loading
            onClicked: saveDialog.open()
        }
        HeaderButton {
            text: qsTr("E-mail…")
            iconId: "mail"
            enabled: !card.loading && !card.busy
            onClicked: card.email()
        }
        HeaderButton {
            text: card.sent ? qsTr("Sent") : qsTr("Send")
            iconId: "postcard"
            primary: true
            enabled: !card.loading && !card.busy && !card.sent && !!App.session && !App.session.signedOut
            onClicked: card.send()
        }
    }

    FolderDialog {
        id: saveDialog
        title: qsTr("Save Postcard")
        onAccepted: card.saveTo(selectedFolder)
    }

    RowLayout {
        anchors.fill: parent
        spacing: 0

        Item {
            id: stage
            Layout.fillWidth: true
            Layout.fillHeight: true
            readonly property real fitWidth: Math.min(width - 2 * Theme.margin - 20, (height - 2 * Theme.margin - 40) * card.aspect)

            Flipable {
                id: flipper
                property bool flipped: false
                anchors.centerIn: parent
                anchors.verticalCenterOffset: -10
                width: stage.fitWidth
                height: width / Math.max(0.1, card.aspect)

                front: CardSide { source: card.frontSource }
                back: CardSide {
                    source: card.backSource
                    // The rubber stamp of a sent card.
                    Label {
                        visible: card.sent
                        anchors.left: parent.left
                        anchors.leftMargin: parent.width * 0.12
                        anchors.bottom: parent.bottom
                        anchors.bottomMargin: parent.height * 0.12
                        rotation: -16
                        text: qsTr("SENT")
                        color: "#c8302c"
                        opacity: 0.82
                        font.pixelSize: parent.height * 0.13
                        font.weight: Font.Black
                        font.letterSpacing: 4
                        padding: Theme.spacingM
                        background: Rectangle { color: "transparent"; border.color: "#c8302c"; border.width: 5; radius: 6 }
                    }
                }

                transform: Rotation {
                    id: rotation
                    origin.x: flipper.width / 2
                    origin.y: flipper.height / 2
                    axis { x: 0; y: 1; z: 0 }
                    angle: flipper.flipped ? 180 : 0
                    Behavior on angle { NumberAnimation { duration: Motion.moving(450); easing.type: Easing.InOutCubic } }
                }

                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: flipper.flipped = !flipper.flipped
                }
                Accessible.role: Accessible.Button
                Accessible.name: qsTr("Turns the card over")
                Accessible.onPressAction: flipper.flipped = !flipper.flipped
                // The keyboard turns it too: a Tab stop, Space or Return.
                activeFocusOnTab: true
                Keys.onSpacePressed: flipper.flipped = !flipper.flipped
                Keys.onReturnPressed: flipper.flipped = !flipper.flipped
                Keys.onEnterPressed: flipper.flipped = !flipper.flipped
                Rectangle {
                    anchors.fill: parent
                    anchors.margins: -4
                    z: -1
                    radius: Theme.radius
                    color: "transparent"
                    border.width: flipper.activeFocus ? 2 : 0
                    border.color: Theme.accent
                }
            }

            BusyIndicator {
                anchors.centerIn: parent
                running: card.loading || card.busy
                visible: running
            }

            Label {
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.bottom: parent.bottom
                anchors.bottomMargin: Theme.spacingM
                text: qsTr("Click the card to turn it over.")
                color: Theme.secondaryText
                font: Theme.smallFont
            }
        }

        Rectangle {
            Layout.fillHeight: true
            implicitWidth: 1
            color: Theme.separator
        }

        ScrollView {
            Layout.fillHeight: true
            Layout.preferredWidth: Theme.isWindows ? 330 : 300
            contentWidth: availableWidth
            clip: true

            ColumnLayout {
                width: parent.width
                spacing: Theme.spacing

                Item { implicitHeight: 4 }
                //: Caption, noun: the picture side of a postcard
                Caption { text: qsTr("Front") }
                GridLayout {
                    Layout.leftMargin: Theme.spacingXxl
                    Layout.rightMargin: Theme.spacingXxl
                    Layout.fillWidth: true
                    columns: 2
                    columnSpacing: Theme.spacingS
                    rowSpacing: Theme.spacingS
                    Repeater {
                        model: ["classic", "edgeToEdge", "airmail", "vintage"]
                        delegate: Button {
                            required property string modelData
                            Layout.fillWidth: true
                            text: page.postcard.styleTitle(modelData)
                            checkable: true
                            checked: page.postcard.style === modelData
                            highlighted: checked
                            onClicked: { page.postcard.style = modelData; flipper.flipped = false }
                        }
                    }
                }
                TextField {
                    Layout.leftMargin: Theme.spacingXxl
                    Layout.rightMargin: Theme.spacingXxl
                    Layout.fillWidth: true
                    placeholderText: qsTr("Lettering, e.g. Greetings from Lisbon")
                    Accessible.name: placeholderText
                    text: page.postcard.greeting
                    onTextEdited: { page.postcard.greeting = text; flipper.flipped = false }
                }

                //: Caption: the text written on the postcard's back
                Caption { text: qsTr("Message") }
                ScrollView {
                    Layout.leftMargin: Theme.spacingXxl
                    Layout.rightMargin: Theme.spacingXxl
                    Layout.fillWidth: true
                    Layout.preferredHeight: 150
                    TextArea {
                        id: messageArea
                        placeholderText: qsTr("Write something nice…")
                        Accessible.name: placeholderText
                        wrapMode: TextEdit.Wrap
                        text: page.postcard.message
                        onTextChanged: if (text !== page.postcard.message) { page.postcard.message = text; flipper.flipped = true }
                    }
                }
                Label {
                    textFormat: Text.PlainText
                    Layout.leftMargin: Theme.spacingXxl
                    Layout.rightMargin: Theme.spacingXxl
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignRight
                    font: Theme.smallFont
                    color: page.postcard.message.length > page.postcard.maximumMessageLength ? Theme.danger : Theme.secondaryText
                    text: qsTr("%1 of %2").arg(page.postcard.message.length).arg(page.postcard.maximumMessageLength)
                }
                TextField {
                    Layout.leftMargin: Theme.spacingXxl
                    Layout.rightMargin: Theme.spacingXxl
                    Layout.fillWidth: true
                    placeholderText: qsTr("To (a name)")
                    Accessible.name: placeholderText
                    text: page.postcard.recipient
                    onTextEdited: { page.postcard.recipient = text; flipper.flipped = true }
                }

                //: Caption, noun: the postage stamp drawn on the postcard
                Caption { text: qsTr("Stamp") }
                Flow {
                    Layout.leftMargin: Theme.spacingXxl
                    Layout.rightMargin: Theme.spacingXxl
                    Layout.fillWidth: true
                    spacing: Theme.spacingS
                    Repeater {
                        model: page.postcard.stampDesigns
                        delegate: Button {
                            required property string modelData
                            text: ({ photo: qsTr("Photo"), heart: qsTr("Heart"), mountain: qsTr("Mountain"),
                                     wave: qsTr("Wave"), star: qsTr("Star") })[modelData]
                            checkable: true
                            checked: page.postcard.stamp === modelData
                            highlighted: checked
                            onClicked: { page.postcard.stamp = modelData; flipper.flipped = true }
                        }
                    }
                }

                Caption { text: qsTr("Sharing"); visible: page.postcard.sent }
                Label {
                    textFormat: Text.PlainText
                    Layout.leftMargin: Theme.spacingXxl
                    Layout.rightMargin: Theme.spacingXxl
                    Layout.fillWidth: true
                    visible: page.postcard.sent
                    wrapMode: Text.Wrap
                    color: Theme.secondaryText
                    text: page.postcard.link.length > 0 ? page.postcard.link : qsTr("The card is in your files, without a public link.")
                }
                RowLayout {
                    Layout.leftMargin: Theme.spacingXxl
                    Layout.rightMargin: Theme.spacingXxl
                    visible: page.postcard.sent && page.postcard.link.length > 0
                    IconButton {
                        text: qsTr("Copy Link")
                        iconId: "copy"
                        onClicked: { App.copyText(page.postcard.link); Notifier.showMessage(qsTr("Copied the postcard's link.")) }
                    }
                    Button {
                        text: qsTr("Open Link")
                        // Only a web link of the account's server (the link comes from the server).
                        enabled: !!App.session
                        onClicked: if (!Links.openServerLink(page.postcard.link, App.session.serverUrl))
                                       Notifier.showMessage(qsTr("The link can't be opened."))
                    }
                }
                Label {
                    Layout.leftMargin: Theme.spacingXxl
                    Layout.rightMargin: Theme.spacingXxl
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    font: Theme.smallFont
                    color: Theme.secondaryText
                    text: page.postcard.canAttach ? qsTr("E-mail attaches both sides of the card.")
                                             : qsTr("E-mail opens your mail app with the text and the link; the pictures are saved for you to attach.")
                }
                Item { implicitHeight: 12 }
            }
        }
    }

    component CardSide: Item {
        property alias source: image.source
        anchors.fill: parent
        Rectangle {
            anchors.fill: parent
            anchors.margins: -1
            color: "transparent"
            border.color: Theme.separator
        }
        Image {
            id: image
            anchors.fill: parent
            cache: false
            fillMode: Image.PreserveAspectFit
            smooth: true
        }
    }

    component Caption: Label {
        textFormat: Text.PlainText
        Layout.leftMargin: Theme.spacingXxl
        Layout.topMargin: Theme.spacingS
        font: Theme.captionFont
        color: Theme.secondaryText
    }
}
