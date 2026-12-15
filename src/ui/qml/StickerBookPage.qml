// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// Stickers (Apple §15.8.2, Apple §15.8.2): the sticker book of the account on this computer, and "Make Sticker" — the
/// system's subject cut-out where the platform has one (Windows AI), otherwise drawing around the subject with the
/// lasso and touching up with the brush. Stickers made on a Mac, iPhone or iPad come in with "Import…".
/// create-finish: a person's sticker pack ("Make Sticker Pack…" on a person's page): the pack's photos one after the
/// other, each starting from a head-and-shoulders outline around the face, added to the book under the person's name.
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
    /// create-finish: the person whose sticker pack is made (set when the page is opened for a pack).
    property string packPerson: ""
    readonly property bool packing: book.packActive
    readonly property alias stickerBook: book

    background: Rectangle { color: Theme.contentBackground }

    StickerBookModel {
        id: book
        session: App.session
        cutFileId: page.cutFileId
        onAdded: stickerId => {
            if (book.packActive)
                return
            Notifier.showMessage(qsTr("Added the sticker to the sticker book."))
            page.closeCut()
        }
        onFailed: message => Notifier.showMessage(message)
        // create-finish: each photo of a pack starts from the outline around the face.
        onPackChanged: {
            if (!book.packActive || book.packFileId <= 0 || page.cutFileId === book.packFileId)
                return
            page.strokes = JSON.parse(book.packOutline)
            page.cutFileId = book.packFileId
            page.updatePreview()
        }
        onPackFinished: (person, count) => {
            Notifier.showMessage(count > 0 ? qsTr("Added %n sticker(s) of %1 to the sticker book.", "", count).arg(person)
                                         : qsTr("No stickers of %1 were added.").arg(person))
            page.packPerson = ""
            page.closeCut()
        }
    }
    Component.onCompleted: if (packPerson.length > 0) book.startPack(packPerson)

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
        case "pack": book.startPack(rest); return "starting"
        case "pack-skip": book.skipPackPhoto(); return String(book.packIndex)
        case "pack-finish": book.finishPack(); return "finished"
        case "pack-outline": return book.packOutline
        case "state": return JSON.stringify({ count: book.count, cutting: page.cutting, preview: book.cutPreview, busy: book.busy,
                                              directory: book.directory(), segmentation: book.segmentationAvailable,
                                              pack: { person: book.packPerson, loading: book.packLoading, index: book.packIndex,
                                                      total: book.packTotal, made: book.packMade.length, fileId: book.packFileId } })
        }
        return "unknown"
    }

    header: PageHeader {
        title: page.packing ? qsTr("Sticker Pack of %1").arg(book.packPerson)
                            : page.cutting ? qsTr("Make Sticker") : qsTr("Stickers")
        subtitle: page.packing ? (book.packLoading ? qsTr("Choosing photos…")
                                                   : qsTr("Photo %1 of %2 · Adjust the outline, then add the sticker").arg(book.packIndex + 1).arg(book.packTotal))
                  : page.cutting ? (book.segmentationAvailable ? "" : qsTr("Draw around the subject"))
                  : qsTr("%n sticker(s)", "", book.count)
        showBack: page.cutting || page.packing || (page.StackView.view && page.StackView.view.depth > 1)
        onBackClicked: {
            if (page.packing)
                book.finishPack()
            else if (page.cutting && page.StackView.view.depth <= 1)
                page.closeCut()
            else
                page.StackView.view.pop()
        }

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
        // create-finish: a pack goes on without this photo.
        HeaderButton {
            visible: page.packing && !book.packLoading
            text: qsTr("Skip Photo")
            iconId: "forward"
            onClicked: book.skipPackPhoto()
        }
        HeaderButton {
            visible: page.cutting
            //: Button, verb: copies the sticker to the clipboard
            text: qsTr("Copy")
            iconId: "copy"
            enabled: book.cutPreview.length > 0
            onClicked: if (book.copyCut()) Notifier.showMessage(qsTr("Copied the sticker."))
        }
        HeaderButton {
            visible: page.cutting
            text: page.packing ? (book.packIndex + 1 < book.packTotal ? qsTr("Add and Next") : qsTr("Add and Finish"))
                               : qsTr("Add to Sticker Book")
            iconId: "sticker"
            primary: true
            enabled: book.cutPreview.length > 0 && !book.busy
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
            Notifier.showMessage(qsTr("Imported %n sticker(s).", "", count))
        }
    }
    FolderDialog {
        id: importFolder
        title: qsTr("Import Sticker Book Folder")
        onAccepted: {
            const count = book.importUrls([selectedFolder])
            Notifier.showMessage(qsTr("Imported %n sticker(s).", "", count))
        }
    }
    FolderDialog {
        id: saveFolder
        property string stickerId
        title: qsTr("Save Sticker")
        onAccepted: if (!book.saveTo(stickerId, selectedFolder)) Notifier.showMessage(qsTr("The sticker couldn't be saved."))
    }

    // create-finish: while the pack's photos are chosen.
    ColumnLayout {
        anchors.centerIn: parent
        visible: page.packing && !page.cutting
        spacing: Theme.spacingL
        BusyIndicator { Layout.alignment: Qt.AlignHCenter; running: parent.visible }
        Label {
            textFormat: Text.PlainText
            Layout.alignment: Qt.AlignHCenter
            color: Theme.secondaryText
            text: qsTr("Choosing photos of %1…").arg(book.packPerson)
        }
    }

    // MARK: The book
    GridView {
        id: bookGrid
        anchors.fill: parent
        anchors.margins: Theme.margin
        visible: !page.cutting && !page.packing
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
                anchors.margins: Theme.spacingS
                radius: Theme.cardRadius
                color: hover.hovered ? Theme.selectionFill : Theme.placeholder
                Image {
                    anchors.fill: parent
                    anchors.margins: Theme.spacingXl
                    source: tile.modelData.source
                    fillMode: Image.PreserveAspectFit
                    asynchronous: true
                    sourceSize: Qt.size(320, 320)
                    mipmap: true
                }
                Label {
                    textFormat: Text.PlainText
                    visible: tile.modelData.pack.length > 0
                    anchors.bottom: parent.bottom
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.bottomMargin: Theme.spacingXs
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
                onDoubleTapped: if (book.copy(tile.modelData.id)) Notifier.showMessage(qsTr("Copied the sticker."))
            }
            Menu {
                id: tileMenu
                MenuItem {
                    //: Button, verb: copies the sticker to the clipboard
                    text: qsTr("Copy")
                    onTriggered: if (book.copy(tile.modelData.id)) Notifier.showMessage(qsTr("Copied the sticker."))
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
            spacing: Theme.spacingL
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
                anchors.bottomMargin: Theme.spacingL
                spacing: Theme.spacingS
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
                Label { text: qsTr("Size"); visible: page.tool !== "lasso"; leftPadding: Theme.spacingM }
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
                    //: Button: removes what was drawn to cut out a sticker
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
            Layout.margins: Theme.spacingXxl
            spacing: Theme.spacing

            //: Caption, noun: how the sticker's edge is drawn
            Label { text: qsTr("Style"); font: Theme.captionFont; color: Theme.secondaryText }
            GridLayout {
                Layout.fillWidth: true
                columns: 2
                columnSpacing: Theme.spacingS
                rowSpacing: Theme.spacingS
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
            Label { text: qsTr("Sticker"); font: Theme.captionFont; color: Theme.secondaryText; Layout.topMargin: Theme.spacingM }
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: width
                radius: Theme.cardRadius
                color: Theme.placeholder
                Image {
                    anchors.fill: parent
                    anchors.margins: Theme.spacingL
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
                textFormat: Text.PlainText
                Layout.fillWidth: true
                visible: !book.segmentationAvailable && !page.packing
                wrapMode: Text.Wrap
                font: Theme.smallFont
                color: Theme.secondaryText
                text: book.segmentationNote
            }
            // create-finish: the stickers of the pack made so far.
            Label {
                textFormat: Text.PlainText
                visible: page.packing && book.packMade.length > 0
                Layout.topMargin: Theme.spacingM
                text: qsTr("%n sticker(s) of %1 so far", "", book.packMade.length).arg(book.packPerson)
                font: Theme.captionFont
                color: Theme.secondaryText
            }
            Flow {
                Layout.fillWidth: true
                visible: page.packing && book.packMade.length > 0
                spacing: Theme.spacingS
                Repeater {
                    model: book.packMade
                    delegate: Image {
                        required property var modelData
                        width: 56
                        height: 56
                        source: modelData.source
                        fillMode: Image.PreserveAspectFit
                        asynchronous: true
                        sourceSize: Qt.size(112, 112)
                        mipmap: true
                    }
                }
            }
            Item { Layout.fillHeight: true }
        }
    }
}
