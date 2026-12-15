// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// Then and now (Apple §15.6, Apple TN-1…TN-4): places photographed in several years. A spot shows its years side by
/// side, the same view first; "Compare" lays two years over each other with a slider; "Play Time-lapse" cross-fades
/// through the years with a slow zoom, the year large in the lower left (Space pauses, Escape closes).
/// create-finish: "Export Video…" writes the time-lapse as an MP4 through the film export (Apple TN-4).
Page {
    id: page
    readonly property var grid: null
    /// Opened from the viewer: the spot around this photo.
    property var aroundFileId: 0
    readonly property bool detail: Object.keys(thenNow.current).length > 0
    readonly property var years: detail ? thenNow.current.years : []
    property int compareFrom: 0
    property int compareTo: Math.max(0, years.length - 1)
    readonly property alias thenNowModel: thenNow

    background: Rectangle { color: Theme.contentBackground }

    ThenNowModel {
        id: thenNow
        session: App.session
        reduceMotion: Motion.reduced // d8-quality: the one Reduce Motion source (was always off)
        onCurrentChanged: { page.compareFrom = 0; page.compareTo = Math.max(0, page.years.length - 1) }
    }
    Component.onCompleted: if (aroundFileId > 0) thenNow.openAround(aroundFileId)

    // create-finish: the time-lapse as a video, written by the film export.
    FilmExporter {
        id: videoExporter
    }

    MediaModel {
        id: yearPhotos
        session: App.session
        source: "ids"
        property bool pending: false
        onItemsReplaced: if (pending && count > 0) { pending = false; Navigator.openViewer(yearPhotos, 0) }
    }
    function openYear(index) {
        const items = page.years[index].items
        if (yearPhotos.key === items && yearPhotos.loaded && yearPhotos.count > 0) {
            Navigator.openViewer(yearPhotos, 0)
            return
        }
        yearPhotos.pending = true
        yearPhotos.key = items
    }

    function automation(argument) {
        const parts = argument.split(" ")
        switch (parts[0]) {
        case "open": thenNow.open(parseInt(parts[1]) || 0); return thenNow.current.title || "none"
        case "around": return String(thenNow.openAround(parseInt(parts[1])))
        case "close": thenNow.close(); return "closed"
        case "play": player.start(); return "playing"
        case "seek": player.time = parseFloat(parts[1]); player.paused = true; return JSON.stringify(thenNow.moment(player.time))
        case "stop": player.stop(); return "stopped"
        case "compare": compare.visible = parts[1] !== "off"; compareSlider.value = parseFloat(parts[2] || "0.5"); return String(compare.visible)
        case "export": exportPanel.open(); thenNow.exportVideo(videoExporter, parts.slice(1).join(" ")); return "exporting"
        case "export-state": return JSON.stringify({ running: videoExporter.running, finished: videoExporter.finished,
                                                     progress: videoExporter.progress, error: videoExporter.error,
                                                     path: videoExporter.outputPath })
        case "state": return JSON.stringify({ loading: thenNow.loading, spots: thenNow.spots.length, detail: page.detail,
                                              title: thenNow.current.title || "", years: page.years.map(y => y.year),
                                              covers: page.years.map(y => y.cover), aligning: thenNow.aligning })
        }
        return "unknown"
    }

    header: PageHeader {
        title: page.detail ? thenNow.current.title : qsTr("Then and Now")
        subtitle: page.detail ? qsTr("%n photo(s)", "", thenNow.current.count)
                              : thenNow.loading ? qsTr("Looking for places you came back to…")
                                                : qsTr("%n place(s) photographed in different years", "", thenNow.spots.length)
        showBack: page.detail || (page.StackView.view && page.StackView.view.depth > 1)
        onBackClicked: {
            if (page.detail && page.aroundFileId <= 0)
                thenNow.close()
            else
                page.StackView.view.pop()
        }
        HeaderButton {
            visible: page.detail
            text: qsTr("Compare")
            iconId: "compare"
            checkable: true
            checked: compare.visible
            onClicked: compare.visible = !compare.visible
        }
        HeaderButton {
            visible: page.detail
            text: qsTr("All Photos from Here")
            iconId: "grid"
            onClicked: page.StackView.view.push(collectionComponent, { title: thenNow.current.place, source: "ids", key: thenNow.allItems() })
        }
        HeaderButton {
            visible: page.detail
            text: qsTr("Export Video…")
            iconId: "film"
            enabled: page.years.length > 1
            onClicked: exportPanel.open()
        }
        HeaderButton {
            visible: page.detail
            text: qsTr("Play Time-lapse")
            iconId: "play"
            primary: true
            onClicked: player.start()
        }
    }
    Component { id: collectionComponent; CollectionPage {} }

    // create-finish: Export Video (Apple TN-4): the time-lapse (1.6 s per year, cross-faded, the year burnt in) as MP4.
    Popup {
        id: exportPanel
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: 420
        padding: 20
        closePolicy: videoExporter.running ? Popup.NoAutoClose : Popup.CloseOnEscape | Popup.CloseOnPressOutside
        contentItem: ColumnLayout {
            spacing: Theme.spacingXl
            Label {
                text: qsTr("Export Video")
                font: Theme.headingFont
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: Theme.secondaryText
                text: qsTr("The time-lapse of %n year(s), without sound, is saved in your Videos folder.", "", page.years.length)
            }
            GridLayout {
                columns: 2
                enabled: !videoExporter.running
                Label { text: qsTr("Size:") }
                ComboBox {
                    Layout.fillWidth: true
                    model: [qsTr("1080p"), qsTr("720p")]
                    currentIndex: videoExporter.resolution === 720 ? 1 : 0
                    onActivated: index => videoExporter.resolution = index === 1 ? 720 : 1080
                }
                Label { text: qsTr("Format:"); visible: videoExporter.codecs.length > 1 }
                ComboBox {
                    Layout.fillWidth: true
                    visible: videoExporter.codecs.length > 1
                    model: videoExporter.codecs.map(c => c === "hevc" ? qsTr("HEVC (smaller)") : qsTr("H.264 (most compatible)"))
                    currentIndex: Math.max(0, videoExporter.codecs.indexOf(videoExporter.codec))
                    onActivated: index => videoExporter.codec = videoExporter.codecs[index]
                }
            }
            ProgressBar {
                Layout.fillWidth: true
                visible: videoExporter.running || videoExporter.finished
                value: videoExporter.progress
            }
            Label {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                visible: text.length > 0
                wrapMode: Text.Wrap
                color: videoExporter.error.length > 0 ? Theme.danger : Theme.secondaryText
                text: videoExporter.error.length > 0 ? videoExporter.error
                      : videoExporter.running ? videoExporter.phase
                      : videoExporter.finished ? qsTr("Saved as “%1”.").arg(videoExporter.outputPath.split("/").pop()) : ""
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                spacing: Theme.spacingM
                Button {
                    text: Theme.isWindows ? qsTr("Show in Explorer") : Theme.isMac ? qsTr("Show in Finder") : qsTr("Show in File Manager")
                    visible: videoExporter.finished
                    onClicked: videoExporter.showInFolder()
                }
                Button {
                    text: qsTr("Save to Nextcloud")
                    visible: videoExporter.finished
                    onClicked: {
                        const copy = videoExporter.uploadCopy()
                        if (copy.length > 0 && Uploads.upload([copy]) > 0)
                            Notifier.showMessage(qsTr("Uploading the video to your Nextcloud."))
                        exportPanel.close()
                    }
                }
                Button {
                    text: videoExporter.running ? qsTr("Cancel") : qsTr("Close")
                    onClicked: videoExporter.running ? videoExporter.cancel() : exportPanel.close()
                }
                Button {
                    text: qsTr("Export")
                    highlighted: true
                    visible: !videoExporter.running && !videoExporter.finished
                    onClicked: thenNow.exportVideo(videoExporter)
                }
            }
        }
    }

    // MARK: All spots
    GridView {
        id: spotGrid
        anchors.fill: parent
        anchors.margins: Theme.margin
        visible: !page.detail
        clip: true
        cellWidth: Math.floor(width / Math.max(1, Math.floor(width / 340)))
        cellHeight: cellWidth * 0.62 + 48
        model: thenNow.spots
        ScrollBar.vertical: ScrollBar {}
        // d8-quality: keyboard (Tab into the grid, arrows, Return opens) and screen readers.
        activeFocusOnTab: true
        keyNavigationEnabled: true
        Keys.onReturnPressed: if (currentIndex >= 0) thenNow.open(currentIndex)
        Keys.onEnterPressed: if (currentIndex >= 0) thenNow.open(currentIndex)
        Accessible.role: Accessible.List
        //: Name of a list, noun, plural: places photographed again years later
        Accessible.name: qsTr("Spots")
        delegate: Item {
            id: spotCard
            required property var modelData
            required property int index
            width: spotGrid.cellWidth
            height: spotGrid.cellHeight
            Accessible.role: Accessible.ListItem
            Accessible.name: modelData.title + ", " + modelData.first.year + " – " + modelData.last.year
            Accessible.onPressAction: thenNow.open(index)
            Rectangle {
                anchors.fill: parent
                anchors.margins: Theme.spacingXs
                color: "transparent"
                radius: Theme.cardRadius
                border.width: spotCard.GridView.isCurrentItem && spotGrid.activeFocus ? 2 : 0
                border.color: Theme.accent
            }
            ColumnLayout {
                anchors.fill: parent
                anchors.margins: Theme.spacingM
                spacing: Theme.spacingS
                Row {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    spacing: 3
                    Repeater {
                        model: [spotCard.modelData.first, spotCard.modelData.last]
                        delegate: Item {
                            id: cellDelegate
                            required property var modelData
                            width: (spotCard.width - 16 - 3) / 2
                            height: parent.height
                            clip: true
                            Rectangle { anchors.fill: parent; color: Theme.placeholder }
                            Image {
                                anchors.fill: parent
                                source: cellDelegate.modelData.preview
                                fillMode: Image.PreserveAspectCrop
                                asynchronous: true
                            }
                            // d8-quality: a scrim under the year (white text over a bright photo).
                            Rectangle {
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.bottom: parent.bottom
                                height: 48
                                gradient: Gradient {
                                    GradientStop { position: 0; color: "transparent" }
                                    GradientStop { position: 0.4; color: Qt.rgba(0, 0, 0, 0.55) }
                                    GradientStop { position: 1; color: Qt.rgba(0, 0, 0, 0.7) }
                                }
                            }
                            Label {
                                textFormat: Text.PlainText
                                anchors.left: parent.left
                                anchors.bottom: parent.bottom
                                anchors.margins: Theme.spacingM
                                text: cellDelegate.modelData.year
                                color: Theme.overlayText
                                font.pixelSize: Theme.fontSize(22)
                                font.weight: Font.Bold
                                style: Text.Raised
                                styleColor: "#80000000"
                            }
                        }
                    }
                }
                Label {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    text: spotCard.modelData.title
                    elide: Text.ElideRight
                    font.weight: Font.DemiBold
                }
            }
            MouseArea {
                anchors.fill: parent
                cursorShape: Qt.PointingHandCursor
                onClicked: thenNow.open(spotCard.index)
            }
        }

        Label {
            anchors.centerIn: parent
            width: Math.min(parent.width - 40, 440)
            visible: !thenNow.loading && thenNow.spots.length === 0
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            color: Theme.secondaryText
            text: qsTr("When you take photos at the same spot in different years, they show up here side by side.")
        }
        BusyIndicator { anchors.centerIn: parent; running: thenNow.loading; visible: running }
    }

    // MARK: One spot: the years side by side
    ListView {
        id: yearList
        anchors.fill: parent
        anchors.margins: Theme.margin
        visible: page.detail && !compare.visible
        orientation: ListView.Horizontal
        spacing: Theme.spacingXl
        clip: true
        model: page.years
        ScrollBar.horizontal: ScrollBar {}
        readonly property int visibleCount: Math.max(2, Math.min(4, Math.floor(width / 360)))
        // d8-quality: keyboard and screen readers, as the spots.
        activeFocusOnTab: true
        keyNavigationEnabled: true
        Keys.onReturnPressed: if (currentIndex >= 0) page.openYear(currentIndex)
        Keys.onEnterPressed: if (currentIndex >= 0) page.openYear(currentIndex)
        Accessible.role: Accessible.List
        Accessible.name: qsTr("Years")
        delegate: Item {
            id: yearCard
            required property var modelData
            required property int index
            Accessible.role: Accessible.ListItem
            Accessible.name: String(modelData.year)
            Accessible.onPressAction: page.openYear(index)
            Rectangle {
                anchors.fill: parent
                anchors.margins: -3
                z: 2
                color: "transparent"
                radius: Theme.cardRadius + 3
                border.width: yearCard.ListView.isCurrentItem && yearList.activeFocus ? 2 : 0
                border.color: Theme.accent
            }
            width: (yearList.width - (yearList.visibleCount - 1) * yearList.spacing) / yearList.visibleCount
            height: yearList.height - 16
            Rectangle { anchors.fill: parent; color: Theme.placeholder; radius: Theme.cardRadius }
            Image {
                id: yearImage
                anchors.fill: parent
                source: yearCard.modelData.previewLarge
                fillMode: Image.PreserveAspectFit
                asynchronous: true
            }
            Column {
                anchors.left: parent.left
                anchors.bottom: parent.bottom
                anchors.margins: Theme.spacingXl
                Label {
                    textFormat: Text.PlainText
                    text: yearCard.modelData.year
                    color: Theme.overlayText
                    font.pixelSize: Theme.fontSize(34)
                    font.weight: Font.Bold
                    style: Text.Raised
                    styleColor: "#90000000"
                }
                Label {
                    text: qsTr("%n photo(s)", "", yearCard.modelData.count)
                    color: Theme.overlayText
                    style: Text.Raised
                    styleColor: "#90000000"
                }
            }
            MouseArea {
                anchors.fill: parent
                cursorShape: Qt.PointingHandCursor
                onClicked: page.openYear(yearCard.index)
            }
        }
        Label {
            anchors.top: parent.top
            anchors.right: parent.right
            visible: thenNow.aligning
            text: qsTr("Finding the same view…")
            color: Theme.secondaryText
            font: Theme.smallFont
        }
    }

    // MARK: Compare two years with a slider
    Item {
        id: compare
        anchors.fill: parent
        anchors.margins: Theme.margin
        visible: false
        ColumnLayout {
            anchors.fill: parent
            spacing: Theme.spacingL
            RowLayout {
                Layout.alignment: Qt.AlignHCenter
                ComboBox {
                    model: page.years.map(y => String(y.year))
                    currentIndex: page.compareFrom
                    onActivated: index => page.compareFrom = index
                }
                Label { text: qsTr("and") }
                ComboBox {
                    model: page.years.map(y => String(y.year))
                    currentIndex: page.compareTo
                    onActivated: index => page.compareTo = index
                }
            }
            Item {
                id: compareStage
                Layout.fillWidth: true
                Layout.fillHeight: true
                Image {
                    id: beforeImage
                    anchors.fill: parent
                    source: page.years.length > 0 ? page.years[page.compareFrom].previewLarge : ""
                    fillMode: Image.PreserveAspectCrop
                    asynchronous: true
                }
                Item {
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    anchors.right: parent.right
                    width: parent.width * (1 - compareSlider.value)
                    clip: true
                    Image {
                        anchors.right: parent.right
                        width: compareStage.width
                        height: compareStage.height
                        source: page.years.length > 0 ? page.years[page.compareTo].previewLarge : ""
                        fillMode: Image.PreserveAspectCrop
                        asynchronous: true
                    }
                }
                Rectangle {
                    x: compareStage.width * compareSlider.value - 1
                    width: 2
                    height: parent.height
                    color: "white"
                }
                YearBadge { anchors.left: parent.left; anchors.bottom: parent.bottom; text: page.years.length > 0 ? page.years[page.compareFrom].year : "" }
                YearBadge { anchors.right: parent.right; anchors.bottom: parent.bottom; text: page.years.length > 0 ? page.years[page.compareTo].year : "" }
                MouseArea {
                    // d8-quality: the slider below does the same by keyboard.
                    property string a11yKeyboardAlternative: "compareSlider"
                    anchors.fill: parent
                    cursorShape: Qt.SplitHCursor
                    onPressed: mouse => compareSlider.value = Math.max(0, Math.min(1, mouse.x / width))
                    onPositionChanged: mouse => compareSlider.value = Math.max(0, Math.min(1, mouse.x / width))
                }
            }
            Slider {
                id: compareSlider
                Layout.fillWidth: true
                from: 0; to: 1; value: 0.5
                Accessible.name: qsTr("Compare the years")
            }
        }
    }

    // MARK: The time-lapse
    Rectangle {
        id: player
        anchors.fill: parent
        visible: false
        color: "black"
        z: 10
        focus: visible
        property real time: 0
        property bool paused: false
        readonly property var moment: visible ? thenNow.moment(time) : ({ from: 0, to: 0, mix: 0, fromScale: 1, toScale: 1, captioned: 0 })

        function start() { time = 0; paused = false; visible = true; forceActiveFocus() }
        function stop() { visible = false }

        Timer {
            interval: 33
            repeat: true
            running: player.visible && !player.paused
            onTriggered: player.time += interval / 1000
        }
        Image {
            anchors.fill: parent
            source: page.years.length > 0 ? page.years[player.moment.from].previewLarge : ""
            fillMode: Image.PreserveAspectFit
            scale: player.moment.fromScale
        }
        Image {
            anchors.fill: parent
            source: page.years.length > 0 ? page.years[player.moment.to].previewLarge : ""
            fillMode: Image.PreserveAspectFit
            opacity: player.moment.mix
            scale: player.moment.toScale
        }
        Label {
            textFormat: Text.PlainText
            anchors.left: parent.left
            anchors.bottom: parent.bottom
            anchors.margins: 32
            text: page.years.length > 0 ? page.years[player.moment.captioned].year : ""
            color: Theme.overlayText
            font.pixelSize: Math.max(40, parent.height * 0.1)
            font.weight: Font.Bold
            style: Text.Raised
            styleColor: "#a0000000"
        }
        Label {
            anchors.top: parent.top
            anchors.right: parent.right
            anchors.margins: Theme.spacingXxl
            text: player.paused ? qsTr("Paused · Space to play, Escape to close") : qsTr("Space to pause, Escape to close")
            color: "#c0ffffff"
            font: Theme.smallFont
        }
        // The whole stage pauses and plays: a button for screen readers; the keyboard has Space (and Escape to close).
        Accessible.role: Accessible.Button
        Accessible.name: player.paused ? qsTr("Play Then and Now") : qsTr("Pause Then and Now")
        Accessible.onPressAction: player.paused = !player.paused
        MouseArea {
            anchors.fill: parent
            onClicked: player.paused = !player.paused
        }
        Keys.onSpacePressed: player.paused = !player.paused
        Keys.onEscapePressed: player.stop()
    }

    component YearBadge: Label {
        textFormat: Text.PlainText
        anchors.margins: Theme.spacingXl
        color: Theme.overlayText
        font.pixelSize: Theme.fontSize(30)
        font.weight: Font.Bold
        style: Text.Raised
        styleColor: "#90000000"
    }
}
