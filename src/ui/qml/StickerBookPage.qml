// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// Stickers (SPEC §15.8.2, Apple §15.8.2): the sticker book of the account on this computer, and "Make Sticker" — the
/// system's subject cut-out where the platform has one (Windows AI), otherwise drawing around the subject with the
/// lasso and touching up with the brush. Stickers made on a Mac, iPhone or iPad come in with "Import…".
Page {
    id: page
    readonly property var grid: null
    /// The photo a sticker is being made from; 0 shows the book.
    property var cutFileId: 0
    property var strokes: []
    property var currentStroke: null
    property string tool: "lasso"
    property string stickerStyle: "outline"
    property real brushWidth: 0.04
    readonly property bool cutting: book.cutFileId > 0
    readonly property alias stickerBook: book

    background: Rectangle { color: Theme.contentBackground }

    StickerBookModel {
        id: book
        session: App.session
        cutFileId: page.cutFileId
        onAdded: stickerId => { window.showMessage(qsTr("Added the sticker to the sticker book.")); page.closeCut() }
        onFailed: message => window.showMessage(message)
    }

    function updatePreview() {
        book.previewCut(JSON.stringify(strokes), stickerStyle)
        drawing.requestPaint()
    }
    function closeCut() {
        strokes = []
        page.cutFileId = 0
        drawing.requestPaint()
    }
    onStickerStyleChanged: if (cutting) updatePreview()

    function automation(argument) {
        const parts = argument.split(" ")
        const rest = parts.slice(1).join(" ")
        switch (parts[0]) {
        case "cut": page.cutFileId = parseInt(parts[1]); return String(book.cutFileId)
        case "strokes": page.strokes = JSON.parse(rest); updatePreview(); return String(page.strokes.length)
        case "style": page.stickerStyle = parts[1]; return page.stickerStyle
        case "add": book.addCut(JSON.stringify(strokes), stickerStyle); return "adding"
        case "import": return String(book.importUrls(rest.split("|").map(p => App.fileUrl(p))))
        case "copy": return String(book.copy(book.stickers[parseInt(parts[1]) || 0].id))
        case "delete": book.remove(book.stickers[parseInt(parts[1]) || 0].id); return String(book.count)
        case "close": closeCut(); return "closed"
        case "state": return JSON.stringify({ count: book.count, cutting: page.cutting, preview: book.cutPreview, busy: book.busy,
                                              directory: book.directory(), segmentation: book.segmentationAvailable })
        }
        return "unknown"
    }

    header: PageHeader {
        title: page.cutting ? qsTr("Make Sticker") : qsTr("Stickers")
        subtitle: page.cutting ? (book.segmentationAvailable ? "" : qsTr("Draw around the subject"))
                               : qsTr("%n sticker(s)", "", book.count)
        showBack: page.cutting || (page.StackView.view && page.StackView.view.depth > 1)
        onBackClicked: page.cutting && page.StackView.view.depth <= 1 ? page.closeCut() : page.StackView.view.pop()

        HeaderButton {
            visible: !page.cutting
            text: qsTr("Import…")
            iconId: "add"
            primary: true
            onClicked: importMenu.popup()
            Menu {
                id: importMenu
                MenuItem { text: qsTr("Import Stickers…"); onTriggered: importFiles.open() }
                MenuItem { text: qsTr("Import Sticker Book Folder…"); onTriggered: importFolder.open() }
            }
        }
        HeaderButton {
            visible: !page.cutting
            text: Theme.isWindows ? qsTr("Show in Explorer") : Theme.isMac ? qsTr("Show in Finder") : qsTr("Show in File Manager")
            iconId: "folder"
            enabled: book.count > 0
            onClicked: Qt.openUrlExternally(App.fileUrl(book.directory()))
        }
        HeaderButton {
            visible: page.cutting
            text: qsTr("Copy")
            iconId: "copy"
            enabled: book.cutPreview.length > 0
            onClicked: if (book.copyCut()) window.showMessage(qsTr("Copied the sticker."))
        }
        HeaderButton {
            visible: page.cutting
            text: qsTr("Add to Sticker Book")
            iconId: "sticker"
            primary: true
            enabled: book.cutPreview.length > 0
            onClicked: book.addCut(JSON.stringify(page.strokes), page.stickerStyle)
        }
    }

    FileDialog {
        id: importFiles
        title: qsTr("Import Stickers")
        fileMode: FileDialog.OpenFiles
        nameFilters: [qsTr("Stickers (*.png)")]
        onAccepted: {
            const count = book.importUrls(selectedFiles)
            window.showMessage(qsTr("Imported %n sticker(s).", "", count))
        }
    }
    FolderDialog {
        id: importFolder
        title: qsTr("Import Sticker Book Folder")
        onAccepted: {
            const count = book.importUrls([selectedFolder])
            window.showMessage(qsTr("Imported %n sticker(s).", "", count))
        }
    }
    FolderDialog {
        id: saveFolder
        property string stickerId
        title: qsTr("Save Sticker")
        onAccepted: if (!book.saveTo(stickerId, selectedFolder)) window.showMessage(qsTr("The sticker couldn't be saved."))
    }

    // MARK: The book
    GridView {
        id: bookGrid
        anchors.fill: parent
        anchors.margins: Theme.margin
        visible: !page.cutting
        clip: true
        cellWidth: Math.floor(width / Math.max(1, Math.floor(width / 170)))
        cellHeight: cellWidth
        model: book.stickers
        ScrollBar.vertical: ScrollBar {}

        delegate: Item {
            id: tile
            required property var modelData
            required property int index
            width: bookGrid.cellWidth
            height: bookGrid.cellHeight

            Rectangle {
                anchors.fill: parent
                anchors.margins: 6
                radius: Theme.cardRadius
                color: hover.hovered ? Theme.selectionFill : Theme.placeholder
                Image {
                    anchors.fill: parent
                    anchors.margins: 12
                    source: tile.modelData.source
                    fillMode: Image.PreserveAspectFit
                    asynchronous: true
                    sourceSize: Qt.size(320, 320)
                    mipmap: true
                }
                Label {
                    visible: tile.modelData.pack.length > 0
                    anchors.bottom: parent.bottom
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.bottomMargin: 4
                    text: tile.modelData.pack
                    font: Theme.smallFont
                    color: Theme.secondaryText
                }
            }
            HoverHandler { id: hover }
            TapHandler {
                acceptedButtons: Qt.RightButton
                onTapped: tileMenu.popup()
            }
            TapHandler {
                onDoubleTapped: if (book.copy(tile.modelData.id)) window.showMessage(qsTr("Copied the sticker."))
            }
            Menu {
                id: tileMenu
                MenuItem {
                    text: qsTr("Copy")
                    onTriggered: if (book.copy(tile.modelData.id)) window.showMessage(qsTr("Copied the sticker."))
                }
                MenuItem {
                    text: qsTr("Save As…")
                    onTriggered: { saveFolder.stickerId = tile.modelData.id; saveFolder.open() }
                }
                MenuSeparator {}
                MenuItem { text: qsTr("Delete"); onTriggered: book.remove(tile.modelData.id) }
            }
            Accessible.role: Accessible.Graphic
            Accessible.name: qsTr("Sticker")
        }

        ColumnLayout {
            anchors.centerIn: parent
            width: Math.min(parent.width - 40, 420)
            visible: book.count === 0
            spacing: 10
            Icon { iconId: "sticker"; size: 48; color: Theme.tertiaryText; Layout.alignment: Qt.AlignHCenter }
            Label {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                font: Theme.sectionFont
                text: qsTr("No Stickers Yet")
            }
            Label {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                color: Theme.secondaryText
                text: qsTr("Open a photo and choose “Make Sticker…”, or import stickers made on your Mac, iPhone or iPad.")
            }
        }
    }

    // MARK: Making a sticker
    RowLayout {
        anchors.fill: parent
        visible: page.cutting
        spacing: 0

        Item {
            id: stage
            Layout.fillWidth: true
            Layout.fillHeight: true
            readonly property real fitWidth: Math.min(width - 2 * Theme.margin, (height - 2 * Theme.margin - 50) * book.cutPhotoAspect)

            Item {
                id: photoArea
                anchors.centerIn: parent
                anchors.verticalCenterOffset: -20
                width: stage.fitWidth
                height: width / Math.max(0.1, book.cutPhotoAspect)

                Image {
                    anchors.fill: parent
                    source: book.cutPhotoSource
                    fillMode: Image.Stretch
                    asynchronous: true
                }
                // What is kept so far, drawn over the photo.
                Canvas {
                    id: drawing
                    anchors.fill: parent
                    onPaint: {
                        const ctx = getContext("2d")
                        ctx.reset()
                        const all = page.currentStroke ? page.strokes.concat([page.currentStroke]) : page.strokes
                        for (const stroke of all) {
                            if (stroke.points.length === 0)
                                continue
                            ctx.beginPath()
                            ctx.moveTo(stroke.points[0][0] * width, stroke.points[0][1] * height)
                            for (const p of stroke.points)
                                ctx.lineTo(p[0] * width, p[1] * height)
                            if (stroke.kind === "lasso") {
                                ctx.closePath()
                                ctx.fillStyle = Qt.rgba(Theme.accent.r, Theme.accent.g, Theme.accent.b, 0.22)
                                ctx.fill()
                                ctx.lineWidth = 2
                                ctx.strokeStyle = Theme.accent
                                ctx.stroke()
                            } else {
                                ctx.lineCap = "round"
                                ctx.lineJoin = "round"
                                ctx.lineWidth = stroke.width * Math.min(width, height)
                                ctx.strokeStyle = stroke.kind === "erase" ? "rgba(224,27,36,0.35)" : Qt.rgba(Theme.accent.r, Theme.accent.g, Theme.accent.b, 0.35)
                                ctx.stroke()
                            }
                        }
                    }
                }
                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.CrossCursor
                    function point(mouse) {
                        return [Math.max(0, Math.min(1, mouse.x / width)), Math.max(0, Math.min(1, mouse.y / height))]
                    }
                    onPressed: mouse => {
                        page.currentStroke = { kind: page.tool, width: page.brushWidth, points: [point(mouse)] }
                        drawing.requestPaint()
                    }
                    onPositionChanged: mouse => {
                        if (!page.currentStroke)
                            return
                        page.currentStroke.points.push(point(mouse))
                        drawing.requestPaint()
                    }
                    onReleased: {
                        if (page.currentStroke)
                            page.strokes = page.strokes.concat([page.currentStroke])
                        page.currentStroke = null
                        page.updatePreview()
                    }
                }
                BusyIndicator {
                    anchors.centerIn: parent
                    running: book.busy
                    visible: running
                }
            }

            // Tools: lasso, brush, erase; brush size; undo and clear.
            RowLayout {
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.bottom: parent.bottom
                anchors.bottomMargin: 10
                spacing: 6
                Repeater {
                    model: [{ id: "lasso", text: qsTr("Lasso") }, { id: "brush", text: qsTr("Brush") }, { id: "erase", text: qsTr("Erase") }]
                    delegate: Button {
                        required property var modelData
                        text: modelData.text
                        checkable: true
                        checked: page.tool === modelData.id
                        highlighted: checked
                        onClicked: page.tool = modelData.id
                    }
                }
                Label { text: qsTr("Size"); visible: page.tool !== "lasso"; leftPadding: 8 }
                Slider {
                    visible: page.tool !== "lasso"
                    implicitWidth: 120
                    from: 0.01; to: 0.12
                    value: page.brushWidth
                    onMoved: page.brushWidth = value
                }
                Button {
                    text: qsTr("Undo")
                    enabled: page.strokes.length > 0
                    onClicked: { page.strokes = page.strokes.slice(0, -1); page.updatePreview() }
                }
                Button {
                    text: qsTr("Clear")
                    enabled: page.strokes.length > 0
                    onClicked: { page.strokes = []; page.updatePreview() }
                }
            }
        }

        Rectangle { Layout.fillHeight: true; implicitWidth: 1; color: Theme.separator }

        ColumnLayout {
            Layout.fillHeight: true
            Layout.fillWidth: false
            Layout.preferredWidth: Theme.isWindows ? 320 : 290
            Layout.maximumWidth: Layout.preferredWidth
            Layout.margins: 16
            spacing: Theme.spacing

            Label { text: qsTr("Style"); font: Theme.captionFont; color: Theme.secondaryText }
            GridLayout {
                Layout.fillWidth: true
                columns: 2
                columnSpacing: 6
                rowSpacing: 6
                Repeater {
                    model: [{ id: "cutout", text: qsTr("Cut-out") }, { id: "outline", text: qsTr("Outline") },
                            { id: "shadow", text: qsTr("Shadow") }, { id: "comic", text: qsTr("Comic") }]
                    delegate: Button {
                        required property var modelData
                        Layout.fillWidth: true
                        text: modelData.text
                        checkable: true
                        checked: page.stickerStyle === modelData.id
                        highlighted: checked
                        onClicked: page.stickerStyle = modelData.id
                    }
                }
            }
            Label { text: qsTr("Sticker"); font: Theme.captionFont; color: Theme.secondaryText; Layout.topMargin: 8 }
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: width
                radius: Theme.cardRadius
                color: Theme.placeholder
                Image {
                    anchors.fill: parent
                    anchors.margins: 10
                    source: book.cutPreview
                    cache: false
                    fillMode: Image.PreserveAspectFit
                    mipmap: true
                }
                Label {
                    anchors.centerIn: parent
                    width: parent.width - 30
                    visible: book.cutPreview.length === 0
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    color: Theme.secondaryText
                    text: qsTr("Draw around the subject with the lasso; add or remove details with the brush.")
                }
            }
            Button {
                visible: book.segmentationAvailable
                text: qsTr("Cut Out Automatically")
                onClicked: book.autoCut(page.stickerStyle)
            }
            Label {
                Layout.fillWidth: true
                visible: !book.segmentationAvailable
                wrapMode: Text.Wrap
                font: Theme.smallFont
                color: Theme.secondaryText
                text: book.segmentationNote
            }
            Item { Layout.fillHeight: true }
        }
    }
}
