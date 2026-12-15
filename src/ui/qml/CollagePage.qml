// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// Collage and card editor (Apple §15.8.3, Apple §15.8.3): the preview on the left, the options on the right as the
/// photo editor has them. Click a photo, then another, to swap them. Export as JPEG or PNG to a folder, or save the
/// JPEG to Nextcloud (the upload folder).
/// create-finish: also a one-page PDF at print size (8 × 8 in, 8 × 10 in, 9 × 6 in, 4.5 × 8 in) and Print…; memories
/// ("Create Card…") and albums ("Create Collage…") open it with their best photos, title and dates.
Page {
    id: page
    readonly property var grid: null
    property var fileIds: []
    property string cardTitle: ""
    property string cardSubtitle: ""
    property int selectedIndex: -1
    readonly property alias collage: collageModel

    background: Rectangle { color: Theme.contentBackground }

    CollageModel {
        id: collageModel
        session: App.session
        onExported: path => Notifier.showMessage(qsTr("Saved “%1”.").arg(path.split("/").pop()), qsTr("Show in Folder"),
                                                 () => Qt.openUrlExternally(App.fileUrl(path.substring(0, path.lastIndexOf("/")))))
        onUploaded: path => Notifier.showMessage(qsTr("Saved to Nextcloud as “%1”.").arg(path.split("/").pop()))
        onFailed: message => Notifier.showMessage(message)
    }
    Component.onCompleted: {
        if (cardTitle.length > 0)
            collageModel.startFrom(fileIds, cardTitle, cardSubtitle)
        else
            collageModel.fileIds = fileIds
    }

    function automation(argument) {
        const parts = argument.split(" ")
        switch (parts[0]) {
        case "style": collageModel.style = parts[1]; return collageModel.style
        case "format": collageModel.format = parts[1]; return collageModel.format
        case "theme": collageModel.theme = parts[1]; return collageModel.theme
        case "spacing": collageModel.spacing = parseFloat(parts[1]); return String(collageModel.spacing)
        case "radius": collageModel.cornerRadius = parseFloat(parts[1]); return String(collageModel.cornerRadius)
        case "background": collageModel.background = parts[1]; return String(collageModel.background)
        case "title": collageModel.title = parts.slice(1).join(" "); return collageModel.title
        case "subtitle": collageModel.subtitle = parts.slice(1).join(" "); return collageModel.subtitle
        case "swap": collageModel.swap(parseInt(parts[1]), parseInt(parts[2])); return JSON.stringify(collageModel.fileIds)
        case "select": page.selectedIndex = parseInt(parts[1]); return String(page.selectedIndex)
        case "shuffle": collageModel.shuffle(); return "shuffled"
        case "render": return String(collageModel.renderToFile(parts[1], parseInt(parts[2]) || 3000))
        case "export": {
            if (parts[2] === "pdf")
                collageModel.exportPdf(App.fileUrl(parts[1]))
            else
                collageModel.exportTo(App.fileUrl(parts[1]), parts[2] || "jpeg")
            return "exporting"
        }
        case "upload": collageModel.saveToNextcloud(); return "uploading"
        case "state": return JSON.stringify({ ids: collageModel.fileIds, cells: collageModel.cells.length, busy: collageModel.busy, loading: collageModel.loading,
                                              style: collageModel.style, format: collageModel.format, preview: collageModel.previewSource,
                                              title: collageModel.title, subtitle: collageModel.subtitle, printSize: collageModel.printSize,
                                              canPrint: collageModel.canPrint })
        }
        return "unknown"
    }

    header: PageHeader {
        //: Noun, page title: a greeting card made of photos
        title: page.cardTitle.length > 0 ? qsTr("Card") : qsTr("Collage")
        subtitle: qsTr("%n photo(s)", "", collageModel.fileIds.length)
        showBack: page.StackView.view && page.StackView.view.depth > 1
        onBackClicked: page.StackView.view.pop()

        HeaderButton {
            text: qsTr("Shuffle")
            iconId: "shuffle"
            onClicked: collageModel.shuffle()
        }
        HeaderButton {
            id: exportButton
            text: qsTr("Export…")
            iconId: "download"
            enabled: !collageModel.busy && collageModel.fileIds.length > 0
            onClicked: exportMenu.popup(exportButton, 0, exportButton.height)
            Menu {
                id: exportMenu
                MenuItem { text: qsTr("Export as JPEG…"); onTriggered: { folderDialog.imageFormat = "jpeg"; folderDialog.open() } }
                MenuItem { text: qsTr("Export as PNG…"); onTriggered: { folderDialog.imageFormat = "png"; folderDialog.open() } }
                // create-finish: a print-size PDF and printing.
                MenuItem {
                    text: qsTr("Export as PDF (%1)…").arg(collageModel.printSize)
                    onTriggered: { folderDialog.imageFormat = "pdf"; folderDialog.open() }
                }
                MenuSeparator { visible: collageModel.canPrint }
                MenuItem {
                    visible: collageModel.canPrint
                    height: visible ? implicitHeight : 0
                    text: qsTr("Print…")
                    onTriggered: collageModel.print()
                }
            }
        }
        HeaderButton {
            text: qsTr("Save to Nextcloud")
            iconId: "upload"
            primary: true
            enabled: !collageModel.busy && collageModel.fileIds.length > 0 && !!App.session && !App.session.signedOut
            onClicked: collageModel.saveToNextcloud()
        }
    }

    FolderDialog {
        id: folderDialog
        property string imageFormat: "jpeg"
        title: qsTr("Export Collage")
        onAccepted: imageFormat === "pdf" ? collageModel.exportPdf(selectedFolder) : collageModel.exportTo(selectedFolder, imageFormat)
    }
    ColorDialog {
        id: colorDialog
        title: qsTr("Background Colour")
        selectedColor: collageModel.background
        onAccepted: collageModel.background = selectedColor
    }

    RowLayout {
        anchors.fill: parent
        spacing: 0

        // The preview: the collage as it will be saved, fitted into the space.
        Item {
            id: stage
            Layout.fillWidth: true
            Layout.fillHeight: true
            readonly property real pad: Theme.margin
            readonly property real fitWidth: Math.min(width - 2 * pad, (height - 2 * pad) * collageModel.aspect)
            readonly property real fitHeight: fitWidth / Math.max(0.1, collageModel.aspect)

            Rectangle {
                id: canvas
                anchors.centerIn: parent
                width: stage.fitWidth
                height: stage.fitHeight
                color: collageModel.background
                border.color: Theme.separator
                border.width: 1

                Image {
                    anchors.fill: parent
                    source: collageModel.previewSource
                    cache: false
                    asynchronous: false
                    fillMode: Image.PreserveAspectFit
                    smooth: true
                }

                // The photo chosen for swapping or removing.
                Repeater {
                    model: page.selectedIndex >= 0 ? page.collage.cells.filter(c => c.index === page.selectedIndex) : []
                    delegate: Rectangle {
                        required property var modelData
                        x: modelData.x * canvas.width
                        y: modelData.y * canvas.height
                        width: modelData.w * canvas.width
                        height: modelData.h * canvas.height
                        rotation: modelData.rotation
                        color: "transparent"
                        border.color: Theme.accent
                        border.width: 3
                        radius: 2
                    }
                }

                // The keyboard does what a click does: a Tab stop; Left and Right choose a photo, with Shift they swap it
                // with its neighbour, Escape lets go ("Remove Photo" is a button beside the collage).
                activeFocusOnTab: true
                Accessible.role: Accessible.List
                Accessible.name: qsTr("Photos in the collage")
                Accessible.description: page.selectedIndex >= 0
                                        ? qsTr("Photo %1 of %2 is chosen. Shift with the arrow keys swaps it with its neighbour.").arg(page.selectedIndex + 1).arg(page.collage.cells.length)
                                        : qsTr("The arrow keys choose a photo.")
                function step(direction, swap) {
                    const count = page.collage.cells.length
                    if (count === 0)
                        return
                    const from = page.selectedIndex
                    const to = from < 0 ? (direction > 0 ? 0 : count - 1) : (from + direction + count) % count
                    if (swap && from >= 0 && to !== from)
                        collageModel.swap(from, to)
                    page.selectedIndex = to
                }
                Keys.onLeftPressed: event => step(-1, (event.modifiers & Qt.ShiftModifier) !== 0)
                Keys.onRightPressed: event => step(1, (event.modifiers & Qt.ShiftModifier) !== 0)
                Keys.onEscapePressed: event => {
                    if (page.selectedIndex >= 0)
                        page.selectedIndex = -1
                    else
                        event.accepted = false
                }
                Rectangle {
                    anchors.fill: parent
                    anchors.margins: -4
                    color: "transparent"
                    border.width: canvas.activeFocus ? 2 : 0
                    border.color: Theme.accent
                }

                MouseArea {
                    property string a11yKeyboardAlternative: "arrow keys on the collage"
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: mouse => {
                        canvas.forceActiveFocus()
                        const index = collageModel.cellAt(mouse.x / width, mouse.y / height)
                        if (index < 0) {
                            page.selectedIndex = -1
                        } else if (page.selectedIndex >= 0 && page.selectedIndex !== index) {
                            collageModel.swap(page.selectedIndex, index)
                            page.selectedIndex = -1
                        } else {
                            page.selectedIndex = page.selectedIndex === index ? -1 : index
                        }
                    }
                }

                BusyIndicator {
                    anchors.centerIn: parent
                    running: collageModel.loading || collageModel.busy
                    visible: running
                }
            }

            Label {
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.bottom: parent.bottom
                anchors.bottomMargin: Theme.spacingS
                text: page.selectedIndex >= 0 ? qsTr("Click another photo to swap them.") : qsTr("Click a photo to swap or remove it.")
                color: Theme.secondaryText
                font: Theme.smallFont
            }
        }

        Rectangle {
            Layout.fillHeight: true
            implicitWidth: 1
            color: Theme.separator
        }

        // The options, as an inspector.
        ScrollView {
            Layout.fillHeight: true
            Layout.preferredWidth: Theme.isWindows ? 320 : 290
            contentWidth: availableWidth
            clip: true

            ColumnLayout {
                width: parent.width
                spacing: Theme.spacing

                Item { implicitHeight: 4 }

                Caption { text: qsTr("Layout") }
                GridLayout {
                    Layout.leftMargin: Theme.spacingXxl
                    Layout.rightMargin: Theme.spacingXxl
                    Layout.fillWidth: true
                    columns: 2
                    columnSpacing: Theme.spacingS
                    rowSpacing: Theme.spacingS
                    Repeater {
                        //: A collage layout: photos in rows and columns
                        model: [{ id: "grid", text: qsTr("Grid") }, { id: "mosaic", text: qsTr("Mosaic") },
                                { id: "polaroid", text: qsTr("Prints") }, { id: "magazine", text: qsTr("Magazine") }]
                        delegate: Button {
                            required property var modelData
                            Layout.fillWidth: true
                            text: modelData.text
                            checkable: true
                            checked: page.collage.style === modelData.id
                            highlighted: checked
                            onClicked: page.collage.style = modelData.id
                        }
                    }
                }

                //: Caption, noun: the collage's shape (square, portrait, landscape)
                Caption { text: qsTr("Format") }
                ComboBox {
                    Layout.leftMargin: Theme.spacingXxl
                    Layout.rightMargin: Theme.spacingXxl
                    Layout.fillWidth: true
                    textRole: "text"
                    valueRole: "id"
                    //: A collage format: as wide as high
                    model: [{ id: "square", text: qsTr("Square") }, { id: "portrait", text: qsTr("Portrait 4:5") },
                            { id: "landscape", text: qsTr("Landscape 3:2") }, { id: "story", text: qsTr("Story 9:16") }]
                    currentIndex: indexOfValue(page.collage.format)
                    onActivated: page.collage.format = currentValue
                }

                //: Caption, noun: the collage's colour scheme
                Caption { text: qsTr("Theme") }
                RowLayout {
                    Layout.leftMargin: Theme.spacingXxl
                    Layout.rightMargin: Theme.spacingXxl
                    spacing: Theme.spacingL
                    Repeater {
                        //: A collage colour theme (white)
                        model: [{ id: "classic", text: qsTr("Classic"), color: "#ffffff" }, { id: "night", text: qsTr("Night"), color: "#15181c" },
                                //: A collage colour theme (cream, like paper)
                                { id: "paper", text: qsTr("Paper"), color: "#f3ead8" }, { id: "ocean", text: qsTr("Ocean"), color: "#0082c9" }]
                        delegate: AbstractButton {
                            id: abstractButtonDelegate
                            required property var modelData
                            implicitWidth: 34
                            implicitHeight: 34
                            hoverEnabled: true
                            ToolTip.visible: hovered
                            ToolTip.text: modelData.text
                            Accessible.name: modelData.text
                            onClicked: page.collage.theme = modelData.id
                            background: Rectangle {
                                radius: width / 2
                                color: abstractButtonDelegate.modelData.color
                                border.width: page.collage.theme === abstractButtonDelegate.modelData.id ? 3 : 1
                                border.color: page.collage.theme === abstractButtonDelegate.modelData.id ? Theme.accent : Theme.separator
                            }
                        }
                    }
                    Item { Layout.fillWidth: true }
                }
                RowLayout {
                    Layout.leftMargin: Theme.spacingXxl
                    Layout.rightMargin: Theme.spacingXxl
                    //: The collage's background colour
                    Label { text: qsTr("Background"); Layout.fillWidth: true }
                    AbstractButton {
                        implicitWidth: 44
                        implicitHeight: 26
                        hoverEnabled: true
                        Accessible.name: qsTr("Background Colour")
                        ToolTip.visible: hovered || visualFocus
                        ToolTip.text: qsTr("Background Colour")
                        onClicked: colorDialog.open()
                        background: Rectangle {
                            radius: Theme.radius
                            color: page.collage.background
                            border.color: Theme.separator
                        }
                    }
                }

                Caption { text: qsTr("Spacing") }
                Slider {
                    Layout.leftMargin: Theme.spacingXl
                    Layout.rightMargin: Theme.spacingXl
                    Layout.fillWidth: true
                    from: 0; to: 6; stepSize: 0.25
                    Accessible.name: qsTr("Spacing")
                    value: page.collage.spacing
                    onMoved: page.collage.spacing = value
                }
                Caption { text: qsTr("Corner Radius") }
                Slider {
                    Layout.leftMargin: Theme.spacingXl
                    Layout.rightMargin: Theme.spacingXl
                    Layout.fillWidth: true
                    from: 0; to: 12; stepSize: 0.5
                    Accessible.name: qsTr("Corner Radius")
                    value: page.collage.cornerRadius
                    enabled: page.collage.style !== "polaroid"
                    onMoved: page.collage.cornerRadius = value
                }

                //: Caption, noun: the title and subtitle written on the collage
                Caption { text: qsTr("Text") }
                TextField {
                    Layout.leftMargin: Theme.spacingXxl
                    Layout.rightMargin: Theme.spacingXxl
                    Layout.fillWidth: true
                    placeholderText: qsTr("Title")
                    Accessible.name: placeholderText
                    text: page.collage.title
                    onTextEdited: page.collage.title = text
                }
                TextField {
                    Layout.leftMargin: Theme.spacingXxl
                    Layout.rightMargin: Theme.spacingXxl
                    Layout.fillWidth: true
                    placeholderText: qsTr("Subtitle")
                    Accessible.name: placeholderText
                    text: page.collage.subtitle
                    enabled: page.collage.title.length > 0
                    onTextEdited: page.collage.subtitle = text
                }

                Caption { text: qsTr("Photos") }
                Label {
                    Layout.leftMargin: Theme.spacingXxl
                    Layout.rightMargin: Theme.spacingXxl
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: Theme.secondaryText
                    text: page.collage.fileIds.length > page.collage.maxPhotos
                          ? qsTr("This layout shows the first %n photo(s).", "", page.collage.maxPhotos)
                          : qsTr("%n photo(s) in the collage.", "", page.collage.fileIds.length)
                }
                Button {
                    Layout.leftMargin: Theme.spacingXxl
                    text: qsTr("Remove Photo")
                    enabled: page.selectedIndex >= 0 && page.collage.fileIds.length > 1
                    onClicked: { page.collage.removeAt(page.selectedIndex); page.selectedIndex = -1 }
                }
                Item { implicitHeight: 12 }
            }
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
