// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// The year in review (Apple §15.1 MF-3): story-shaped cards, one page at a time (← → keys, page dots), "Play Film" (the
/// year's recap memory as a film), "Export Video…" (the cards cross-faded) and "Save Cards as Images…" (1080 × 1920 PNGs).
Page {
    id: page

    property int year: 0
    readonly property var grid: null
    readonly property bool reduceMotion: filmFont.reduceMotion

    background: Rectangle { color: Theme.contentBackground }

    FilmYearReviewModel {
        id: review
        session: App.session
        year: page.year
    }

    FilmExporter {
        id: cardExporter
    }

    header: PageHeader {
        title: qsTr("Year in Review %1").arg(page.year)
        subtitle: review.loaded ? qsTr("%n card(s)", "", review.cards.length) : ""
        showBack: StackView.view && StackView.view.depth > 1
        onBackClicked: StackView.view.pop()
        HeaderButton {
            text: qsTr("Play Film")
            iconId: "film"
            primary: true
            enabled: !!review.recap.fileIds
            onClicked: Navigator.playFilm(review.recap)
        }
        HeaderButton {
            id: shareButton
            //: Button, verb: share the year in review
            text: qsTr("Share")
            iconId: "share"
            enabled: review.cards.length > 0 && !cardExporter.running && !capture.running
            onClicked: shareMenu.popup(shareButton, 0, shareButton.height)
        }
    }

    Menu {
        id: shareMenu
        MenuItem {
            text: qsTr("Export Video…")
            onTriggered: capture.start("video")
        }
        MenuItem {
            text: qsTr("Save Cards as Images…")
            onTriggered: folderDialog.open()
        }
    }

    FolderDialog {
        id: folderDialog
        title: qsTr("Save Cards as Images")
        onAccepted: capture.start("images", selectedFolder.toString())
    }

    ListView {
        id: pages
        anchors.fill: parent
        anchors.bottomMargin: 36
        orientation: ListView.Horizontal
        snapMode: ListView.SnapOneItem
        highlightRangeMode: ListView.StrictlyEnforceRange
        highlightMoveDuration: page.reduceMotion ? 0 : 320
        boundsBehavior: Flickable.StopAtBounds
        clip: true
        focus: true
        keyNavigationEnabled: true
        model: review.cards
        delegate: Item {
            id: cellDelegate
            required property var modelData
            required property int index
            width: pages.width
            height: pages.height
            FilmYearReviewCard {
                anchors.centerIn: parent
                // Scaled to fit, at the 360 × 640 design.
                scale: Math.min((parent.width - 32) / 360, (parent.height - 24) / 640)
                cardData: cellDelegate.modelData
                current: pages.currentIndex === cellDelegate.index
                reduceMotion: page.reduceMotion
                serifFamily: filmFont.serifFamily
            }
        }
        Keys.onLeftPressed: decrementCurrentIndex()
        Keys.onRightPressed: incrementCurrentIndex()
    }

    // For the serif family only.
    FilmController { id: filmFont }

    PageIndicator {
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: Theme.spacingM
        count: pages.count
        currentIndex: pages.currentIndex
        interactive: true
        onCurrentIndexChanged: pages.currentIndex = currentIndex
    }

    Label {
        textFormat: Text.PlainText
        anchors.centerIn: parent
        visible: review.loaded && review.cards.length === 0
        text: qsTr("There are not enough photos from %1 for a review.").arg(page.year)
        color: Theme.secondaryText
    }

    // The cards drawn one by one at 1080 × 1920, off screen, for the video or the images.
    Item {
        id: capture
        property bool running: false
        property string mode
        property string folder
        property int index: 0
        x: -width - 100
        width: 360
        height: 640
        FilmYearReviewCard {
            id: captureCard
            anchors.fill: parent
            cardData: capture.running ? review.cards[capture.index] : ({})
            current: true
            reduceMotion: true
            serifFamily: filmFont.serifFamily
        }
        Timer {
            id: settle
            interval: 600
            onTriggered: captureCard.grabToImage(result => capture.grabbed(result), Qt.size(1080, 1920))
        }
        function start(mode, folder) {
            capture.mode = mode
            capture.folder = folder || ""
            capture.index = 0
            capture.running = true
            settle.restart()
        }
        function grabbed(result) {
            if (mode === "images") {
                const name = "%1-%2.png".arg(page.year).arg(String(index + 1).padStart(2, "0"))
                cardExporter.saveImage(result.image, folder, name)
            } else {
                cardExporter.addCard(result.image)
            }
            if (index + 1 < review.cards.length) {
                index += 1
                settle.restart()
                return
            }
            running = false
            if (mode === "video") {
                cardExporter.startCards(qsTr("Year in Review %1").arg(page.year))
                exportPanel.open()
            } else {
                Notifier.showMessage(qsTr("Saved %n card(s).", "", review.cards.length))
            }
        }
    }

    Popup {
        id: exportPanel
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: 380
        padding: 20
        closePolicy: cardExporter.running ? Popup.NoAutoClose : Popup.CloseOnEscape
        contentItem: ColumnLayout {
            spacing: Theme.spacingL
            Label { text: qsTr("Export Video"); font: Theme.headingFont }
            ProgressBar { Layout.fillWidth: true; value: cardExporter.progress }
            Label {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: Theme.secondaryText
                text: cardExporter.error.length > 0 ? cardExporter.error
                      : cardExporter.running ? cardExporter.phase
                      : cardExporter.finished ? qsTr("Saved as “%1”.").arg(cardExporter.outputPath.split("/").pop()) : ""
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Button {
                    visible: cardExporter.finished
                    text: Theme.isWindows ? qsTr("Show in Explorer") : Theme.isMac ? qsTr("Show in Finder") : qsTr("Show in File Manager")
                    onClicked: cardExporter.showInFolder()
                }
                Button {
                    visible: cardExporter.finished
                    text: qsTr("Save to Nextcloud")
                    onClicked: {
                        const copy = cardExporter.uploadCopy()
                        if (copy.length > 0 && Uploads.upload([copy]) > 0)
                            Notifier.showMessage(qsTr("Uploading the video to your Nextcloud."))
                        exportPanel.close()
                    }
                }
                Button {
                    text: cardExporter.running ? qsTr("Cancel") : qsTr("Close")
                    onClicked: cardExporter.running ? cardExporter.cancel() : exportPanel.close()
                }
            }
        }
    }

    /// The automation hook's `page` command.
    function automation(argument) {
        if (argument.startsWith("card "))
            pages.currentIndex = parseInt(argument.substring(5))
        else if (argument.startsWith("export"))
            capture.start("video")
        else if (argument.startsWith("images "))
            capture.start("images", "file://" + argument.substring(7))
        return JSON.stringify({ year: page.year, cards: review.cards.map(c => c.kind), current: pages.currentIndex,
                                capturing: capture.running, exporting: cardExporter.running, progress: cardExporter.progress,
                                exported: cardExporter.outputPath, finished: cardExporter.finished, error: cardExporter.error })
    }

    Component.onCompleted: pages.forceActiveFocus()
}
