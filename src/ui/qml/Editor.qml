// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtCore
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// The photo editor (SPEC §7.15, Apple §7.16): the photo on a dark stage, a side panel with Adjust, Crop, Filters,
/// Curves and Color, undo and redo with a history, before/after (hold \ or the button), Copy/Paste Edits, Revert to
/// Original, Save as Copy and Apply Edits to the File. Done saves the edit recipe; the original is never changed.
FocusScope {
    id: editor

    property var fileId: 0
    property string title: ""
    /// What to do once the recipe is saved: "", "copy" (Save as Copy) or "apply" (Apply Edits to the File).
    property string pendingAction: ""
    readonly property alias model: editorModel
    /// The tool shown: an index into `tools` (automation's "edit-tab").
    property int tab: 0
    // edit2: the editor's tools as the Apple app orders them; RAW and Live only for such photos.
    readonly property var allTools: ["adjust", "crop", "remove", "presets", "filters", "curves", "color", "masks", "raw", "live"]
    readonly property var tools: allTools.filter(t => (t !== "raw" || editorModel.isRaw) && (t !== "live" || editorModel.isLivePhoto))
    readonly property string tool: tools[Math.max(0, Math.min(tab, tools.length - 1))]
    readonly property var toolTitles: ({
        //: Editor tool, verb: light and colour sliders
        adjust: qsTr("Adjust"), crop: qsTr("Crop"), remove: qsTr("Remove"), presets: qsTr("Presets"), filters: qsTr("Filters"),
        curves: qsTr("Curves"), color: qsTr("Color"), masks: qsTr("Masks"), raw: qsTr("RAW"), live: qsTr("Live")
    })
    signal closed(bool saved, string action)

    focus: true

    function done() {
        if (editorModel.newerFormat && editorModel.modified)
            newerDialog.open()
        else
            editorModel.save()
    }
    function cancel() {
        if (editorModel.modified)
            discardDialog.open()
        else
            editor.closed(false, "")
    }

    EditorModel {
        id: editorModel
        session: App.session
        fileId: editor.fileId
        cropMode: editor.tool === "crop"
        onSaved: editor.closed(true, editor.pendingAction)
    }

    Rectangle {
        anchors.fill: parent
        color: Theme.contentBackground
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        PageHeader {
            id: header
            Layout.fillWidth: true
            title: qsTr("Edit")
            subtitle: editor.title
            leading: [
                Button {
                    text: qsTr("Cancel")
                    flat: Theme.isWindows
                    onClicked: editor.cancel()
                }
            ]

            HeaderButton {
                iconId: "undo"
                text: qsTr("Undo")
                enabled: editorModel.canUndo
                onClicked: editorModel.undo()
            }
            HeaderButton {
                iconId: "redo"
                text: qsTr("Redo")
                enabled: editorModel.canRedo
                onClicked: editorModel.redo()
            }
            HeaderButton {
                id: compareButton
                iconId: "compare"
                text: qsTr("Show Original (hold \\)")
                checked: editorModel.showOriginal
                onPressedChanged: editorModel.showOriginal = pressed
            }
            HeaderButton {
                iconId: "auto"
                text: qsTr("Auto-enhance")
                checkable: true
                checked: editorModel.autoEnhance
                onClicked: editorModel.autoEnhance = !editorModel.autoEnhance
            }
            HeaderButton {
                id: moreButton
                iconId: "more"
                //: Button that opens a menu with further commands
                text: qsTr("More")
                onClicked: moreMenu.popup(moreButton, 0, moreButton.height)
                Menu {
                    id: moreMenu
                    MenuItem { action: Commands.all.copyEdits }
                    MenuItem { action: Commands.all.pasteEdits }
                    MenuSeparator {}
                    MenuItem {
                        text: qsTr("Save as Copy")
                        enabled: !editorModel.isOriginal
                        onTriggered: {
                            editor.pendingAction = "copy"
                            editorModel.save()
                        }
                    }
                    MenuItem {
                        text: qsTr("Apply Edits to the File…")
                        enabled: !editorModel.isOriginal
                        onTriggered: applyDialog.open()
                    }
                    MenuItem {
                        text: qsTr("Restore Original…")
                        onTriggered: restoreDialog.open()
                    }
                    MenuSeparator {}
                    MenuItem {
                        text: qsTr("Revert to Original")
                        enabled: !editorModel.isOriginal
                        onTriggered: editorModel.revertToOriginal()
                    }
                }
            }
            Button {
                text: qsTr("Done")
                highlighted: enabled
                enabled: editorModel.ready
                onClicked: editor.done()
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            // The stage: always dark, as photo editors are.
            Rectangle {
                id: stage
                Layout.fillWidth: true
                Layout.fillHeight: true
                color: "#1e1e1e"
                clip: true

                EditorCanvas {
                    id: editorCanvas
                    anchors.fill: parent
                    anchors.margins: 28
                    model: editorModel
                    onWidthChanged: editorModel.viewportSize = Qt.size(width * Screen.devicePixelRatio, height * Screen.devicePixelRatio)
                    onHeightChanged: editorModel.viewportSize = Qt.size(width * Screen.devicePixelRatio, height * Screen.devicePixelRatio)
                }
                CropOverlay {
                    anchors.fill: editorCanvas
                    visible: editor.tool === "crop" && editorModel.ready && !editorModel.showOriginal
                    model: editorModel
                    canvas: editorCanvas
                }
                // edit2: painting what to remove.
                EditRemoveOverlay {
                    anchors.fill: editorCanvas
                    visible: editor.tool === "remove" && editorModel.ready && !editorModel.showOriginal
                    model: editorModel
                    canvas: editorCanvas
                    radius: removePanel.radius
                }
                BusyIndicator {
                    anchors.centerIn: parent
                    running: !editorModel.ready
                    visible: running
                }
                Label {
                    anchors.top: parent.top
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.topMargin: Theme.spacingS
                    visible: editorModel.showOriginal
                    //: Label over the photo while the unedited original is shown
                    text: qsTr("Original")
                    color: Theme.overlayText
                    font: Theme.smallFont
                    padding: Theme.spacingXs
                    leftPadding: Theme.spacingL
                    rightPadding: Theme.spacingL
                    background: Rectangle { radius: height / 2; color: Theme.scrim }
                }
                // Written by a newer version: editing here replaces that edit.
                Label {
                    anchors.bottom: parent.bottom
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.bottomMargin: Theme.spacingM
                    width: Math.min(implicitWidth, parent.width - 32)
                    visible: editorModel.newerFormat
                    wrapMode: Text.Wrap
                    horizontalAlignment: Text.AlignHCenter
                    text: qsTr("This photo was edited with a newer version of Nextcloud Photos. You are editing the original; saving replaces that edit.")
                    color: Theme.overlayText
                    padding: Theme.spacingM
                    background: Rectangle { radius: Theme.radius; color: "#cc000000" }
                }
            }

            Rectangle {
                Layout.fillHeight: true
                Layout.preferredWidth: 1
                color: Theme.separator
            }

            Pane {
                id: panel
                Layout.fillHeight: true
                Layout.preferredWidth: Theme.isWindows ? 340 : 312
                padding: 0
                background: Rectangle { color: Theme.palette.window }

                ColumnLayout {
                    anchors.fill: parent
                    spacing: 0

                    // edit2: the tools as a row of icon buttons (all of them fit the panel on every look; the
                    // chosen tool's name is the heading below), as the Apple app's tool bar.
                    Flow {
                        id: tabs
                        Layout.fillWidth: true
                        Layout.leftMargin: Theme.margin - 6
                        Layout.rightMargin: Theme.margin - 6
                        Layout.topMargin: Theme.spacingS
                        spacing: 0
                        Accessible.role: Accessible.PageTabList
                        Repeater {
                            model: editor.tools
                            IconToolButton {
                                required property string modelData
                                required property int index
                                width: Math.floor(tabs.width / Math.max(editor.tools.length, 8))
                                iconId: modelData === "live" ? "live" : "tool-" + modelData
                                display: AbstractButton.IconOnly
                                text: editor.toolTitles[modelData]
                                checkable: true
                                checked: editor.tool === modelData
                                onClicked: editor.tab = index
                                Accessible.role: Accessible.PageTab
                                Accessible.name: text
                                ToolTip.visible: hovered || visualFocus
                                ToolTip.delay: 500
                                ToolTip.text: text
                            }
                        }
                    }
                    Label {
                        textFormat: Text.PlainText
                        Layout.leftMargin: Theme.margin
                        Layout.topMargin: 2
                        Layout.bottomMargin: Theme.spacingXs
                        text: editor.toolTitles[editor.tool]
                        font: Theme.sectionFont
                    }

                    StackLayout {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Layout.minimumHeight: 0
                        Layout.preferredHeight: 0
                        // A panel taller than the room left (short windows) ends at the History, never under it.
                        clip: true
                        currentIndex: editor.allTools.indexOf(editor.tool)

                        // Adjust: the Apple editor's sliders, in its order.
                        ScrollView {
                            id: adjustScroll
                            contentWidth: availableWidth
                            clip: true
                            ColumnLayout {
                                width: adjustScroll.availableWidth - 2 * Theme.margin
                                x: Theme.margin
                                spacing: Theme.spacingS
                                Item { implicitHeight: 4 }
                                Switch {
                                    text: qsTr("Auto-enhance")
                                    checked: editorModel.autoEnhance
                                    onToggled: editorModel.autoEnhance = checked
                                }
                                //: Slider group in the photo editor, noun: brightness, exposure, contrast (not "lightweight")
                                Label { text: qsTr("Light"); font: Theme.captionFont; color: Theme.secondaryText; Layout.topMargin: Theme.spacingS }
                                EditorSlider { model: editorModel; name: "exposure"; label: qsTr("Exposure"); from: -2; to: 2 }
                                EditorSlider { model: editorModel; name: "brightness"; label: qsTr("Brightness"); from: -0.5; to: 0.5 }
                                EditorSlider { model: editorModel; name: "contrast"; label: qsTr("Contrast"); from: 0.5; to: 1.5; neutral: 1 }
                                EditorSlider { model: editorModel; name: "highlights"; label: qsTr("Highlights"); from: 0; to: 1; neutral: 1 }
                                EditorSlider { model: editorModel; name: "shadows"; label: qsTr("Shadows"); from: -1; to: 1 }
                                //: Slider group in the photo editor
                                Label { text: qsTr("Color"); font: Theme.captionFont; color: Theme.secondaryText; Layout.topMargin: Theme.spacingS }
                                EditorSlider { model: editorModel; name: "saturation"; label: qsTr("Saturation"); from: 0; to: 2; neutral: 1 }
                                EditorSlider { model: editorModel; name: "vibrance"; label: qsTr("Vibrance"); from: -1; to: 1 }
                                EditorSlider { model: editorModel; name: "warmth"; label: qsTr("Warmth"); from: -1; to: 1 }
                                EditorSlider { model: editorModel; name: "tint"; label: qsTr("Tint"); from: -1; to: 1 }
                                //: Slider group in the photo editor: sharpness and noise
                                Label { text: qsTr("Detail"); font: Theme.captionFont; color: Theme.secondaryText; Layout.topMargin: Theme.spacingS }
                                EditorSlider { model: editorModel; name: "sharpness"; label: qsTr("Sharpness"); from: 0; to: 2 }
                                EditorSlider { model: editorModel; name: "vignette"; label: qsTr("Vignette"); from: 0; to: 2 }
                                EditorSlider { model: editorModel; name: "noiseReduction"; label: qsTr("Noise Reduction"); from: 0; to: 1 }
                                EditorSlider { model: editorModel; name: "colorNoiseReduction"; label: qsTr("Color Noise"); from: 0; to: 1 }
                                Label {
                                    textFormat: Text.PlainText
                                    Layout.fillWidth: true
                                    visible: editorModel.maskNote.length > 0
                                    text: editorModel.maskNote
                                    wrapMode: Text.Wrap
                                    color: Theme.secondaryText
                                    font: Theme.smallFont
                                }
                                Button {
                                    text: qsTr("Reset Adjustments")
                                    onClicked: editorModel.resetAdjustments()
                                }
                                Item { implicitHeight: 8 }
                            }
                        }

                        // Crop and rotate.
                        ColumnLayout {
                            spacing: Theme.spacingL
                            Item { implicitHeight: 4 }
                            EditorSlider {
                                Layout.leftMargin: Theme.margin
                                Layout.rightMargin: Theme.margin
                                model: editorModel
                                name: "straighten"
                                label: qsTr("Straighten")
                                from: -45
                                to: 45
                                unit: "°"
                            }
                            RowLayout {
                                Layout.leftMargin: Theme.margin - 4
                                spacing: 2
                                IconToolButton {
                                    iconId: "rotate-left"
                                    text: qsTr("Rotate Left")
                                    display: AbstractButton.IconOnly
                                    onClicked: editorModel.rotate(false)
                                    ToolTip.visible: hovered || visualFocus
                                    ToolTip.text: text
                                }
                                IconToolButton {
                                    iconId: "rotate"
                                    text: qsTr("Rotate Right")
                                    display: AbstractButton.IconOnly
                                    onClicked: editorModel.rotate(true)
                                    ToolTip.visible: hovered || visualFocus
                                    ToolTip.text: text
                                }
                                IconToolButton {
                                    iconId: "flip"
                                    text: qsTr("Flip")
                                    display: AbstractButton.IconOnly
                                    onClicked: editorModel.flip()
                                    ToolTip.visible: hovered || visualFocus
                                    ToolTip.text: text
                                }
                            }
                            Label {
                                Layout.leftMargin: Theme.margin
                                text: qsTr("Aspect Ratio")
                                font: Theme.captionFont
                                color: Theme.secondaryText
                            }
                            ButtonGroup { id: aspectGroup }
                            GridLayout {
                                Layout.leftMargin: Theme.margin
                                Layout.rightMargin: Theme.margin
                                columns: 2
                                columnSpacing: Theme.spacingXl
                                rowSpacing: 0
                                Repeater {
                                    model: [
                                        //: Crop ratio: any shape
                                        { name: "free", label: qsTr("Freeform") }, { name: "original", label: qsTr("Original") },
                                        //: Crop ratio 1:1
                                        { name: "square", label: qsTr("Square") }, { name: "4:3", label: "4:3" },
                                        { name: "16:9", label: "16:9" }, { name: "3:2", label: "3:2" }
                                    ]
                                    RadioButton {
                                        required property var modelData
                                        text: modelData.label
                                        ButtonGroup.group: aspectGroup
                                        checked: { void editorModel.revision; return editorModel.aspect === modelData.name }
                                        onClicked: editorModel.setAspect(modelData.name)
                                    }
                                }
                            }
                            CheckBox {
                                Layout.leftMargin: Theme.margin
                                text: qsTr("Lock Aspect Ratio")
                                checked: editorModel.aspectLocked
                                onToggled: editorModel.aspectLocked = checked
                            }
                            Button {
                                Layout.leftMargin: Theme.margin
                                text: qsTr("Reset")
                                onClicked: editorModel.resetGeometry()
                            }
                            Item { Layout.fillHeight: true }
                        }

                        // edit2: Remove — paint over what should go.
                        EditRemovePanel {
                            id: removePanel
                            model: editorModel
                        }

                        // edit2: Presets — built-in and the user's looks (shared with the Apple app).
                        EditPresetsPanel {
                            model: editorModel
                            active: editor.tool === "presets"
                        }

                        // Filters (looks), each shown on the photo.
                        GridView {
                            id: filterGrid
                            clip: true
                            leftMargin: Theme.margin - 4
                            topMargin: Theme.spacingL
                            cellWidth: Math.floor((width - leftMargin) / 3)
                            cellHeight: cellWidth + 22
                            model: editorModel.filters
                            delegate: Item {
                                id: cellDelegate
                                required property string modelData
                                width: filterGrid.cellWidth
                                height: filterGrid.cellHeight
                                readonly property bool selected: { void editorModel.revision; return editorModel.filter === modelData }
                                Rectangle {
                                    id: thumbFrame
                                    anchors.horizontalCenter: parent.horizontalCenter
                                    y: 2
                                    width: parent.width - 10
                                    height: width
                                    radius: Theme.radius + 2
                                    color: "transparent"
                                    border.width: parent.selected ? 2 : 0
                                    border.color: Theme.accent
                                    EditorCanvas {
                                        anchors.fill: parent
                                        anchors.margins: 3
                                        model: editorModel
                                        variant: cellDelegate.modelData
                                        fill: true
                                        clip: true
                                    }
                                }
                                Label {
                                    textFormat: Text.PlainText
                                    anchors.top: thumbFrame.bottom
                                    anchors.topMargin: 2
                                    anchors.horizontalCenter: parent.horizontalCenter
                                    width: parent.width - 4
                                    horizontalAlignment: Text.AlignHCenter
                                    elide: Text.ElideRight
                                    font: Theme.smallFont
                                    color: parent.selected ? Theme.accent : Theme.text
                                    text: ({
                                        //: Name of the first filter: no filter, the photo as it is
                                        none: qsTr("Original"), vivid: qsTr("Vivid"), vividWarm: qsTr("Vivid Warm"),
                                        vividCool: qsTr("Vivid Cool"), dramatic: qsTr("Dramatic"), mono: qsTr("Mono"),
                                        silvertone: qsTr("Silvertone"), noir: qsTr("Noir")
                                    })[cellDelegate.modelData] || cellDelegate.modelData
                                }
                                TapHandler { onTapped: editorModel.filter = cellDelegate.modelData }
                            }
                        }

                        // Curves.
                        ColumnLayout {
                            spacing: Theme.spacingL
                            Item { implicitHeight: 2 }
                            ComboBox {
                                id: channelBox
                                Layout.leftMargin: Theme.margin
                                Layout.rightMargin: Theme.margin
                                Layout.fillWidth: true
                                //: Curve channel: all colours together
                                model: [qsTr("RGB"), qsTr("Red"), qsTr("Green"), qsTr("Blue")]
                            }
                            CurvesView {
                                Layout.leftMargin: Theme.margin
                                Layout.rightMargin: Theme.margin
                                Layout.fillWidth: true
                                Layout.preferredHeight: width
                                model: editorModel
                                channel: channelBox.currentIndex
                            }
                            Label {
                                Layout.leftMargin: Theme.margin
                                Layout.rightMargin: Theme.margin
                                Layout.fillWidth: true
                                wrapMode: Text.Wrap
                                text: qsTr("Click to add a point, drag to move it, double-click to remove it.")
                                color: Theme.secondaryText
                                font: Theme.smallFont
                            }
                            Button {
                                Layout.leftMargin: Theme.margin
                                text: qsTr("Reset Curve")
                                onClicked: editorModel.resetCurve(channelBox.currentIndex)
                            }
                            Item { Layout.fillHeight: true }
                        }

                        // Color: hue, saturation and luminance of eight ranges.
                        ColumnLayout {
                            id: colorPanel
                            property int band: 0
                            readonly property var bands: ["red", "orange", "yellow", "green", "aqua", "blue", "purple", "magenta"]
                            readonly property var swatches: ["#e5484d", "#f76b15", "#ffc53d", "#30a46c", "#12a594", "#3e63dd", "#8e4ec6", "#d6409f"]
                            //: A colour range of the colour mixer
                            readonly property var names: [qsTr("Red"), qsTr("Orange"), qsTr("Yellow"), qsTr("Green"), qsTr("Aqua"),
                                                          qsTr("Blue"), qsTr("Purple"), qsTr("Magenta")]
                            spacing: Theme.spacingL
                            Item { implicitHeight: 4 }
                            Row {
                                Layout.leftMargin: Theme.margin
                                spacing: Theme.spacingS
                                Repeater {
                                    model: 8
                                    Rectangle {
                                        id: cellDelegate2
                                        required property int index
                                        width: 28
                                        height: 28
                                        radius: height / 2
                                        color: colorPanel.swatches[index]
                                        border.width: {
                                            void editorModel.revision
                                            return colorPanel.band === index ? 3 : editorModel.mixerBandChanged(index) ? 1 : 0
                                        }
                                        border.color: colorPanel.band === index ? Theme.text : Theme.secondaryText
                                        Accessible.role: Accessible.RadioButton
                                        Accessible.name: colorPanel.names[index]
                                        TapHandler { onTapped: colorPanel.band = cellDelegate2.index }
                                        ToolTip.visible: hover.hovered
                                        ToolTip.text: colorPanel.names[index]
                                        HoverHandler { id: hover }
                                    }
                                }
                            }
                            Label {
                                textFormat: Text.PlainText
                                Layout.leftMargin: Theme.margin
                                text: colorPanel.names[colorPanel.band]
                                font: Theme.sectionFont
                            }
                            EditorSlider {
                                Layout.leftMargin: Theme.margin
                                Layout.rightMargin: Theme.margin
                                model: editorModel
                                name: "mixer." + colorPanel.bands[colorPanel.band] + ".hue"
                                label: qsTr("Hue")
                            }
                            EditorSlider {
                                Layout.leftMargin: Theme.margin
                                Layout.rightMargin: Theme.margin
                                model: editorModel
                                name: "mixer." + colorPanel.bands[colorPanel.band] + ".saturation"
                                label: qsTr("Saturation")
                            }
                            EditorSlider {
                                Layout.leftMargin: Theme.margin
                                Layout.rightMargin: Theme.margin
                                model: editorModel
                                name: "mixer." + colorPanel.bands[colorPanel.band] + ".luminance"
                                label: qsTr("Luminance")
                            }
                            Button {
                                Layout.leftMargin: Theme.margin
                                text: qsTr("Reset Colors")
                                onClicked: editorModel.resetMixer()
                            }
                            Item { Layout.fillHeight: true }
                        }

                        // edit2: Masks, RAW, Live.
                        EditMasksPanel { model: editorModel }
                        EditRawPanel { model: editorModel }
                        EditLivePanel { model: editorModel }
                    }

                    // History: every step, the current one marked; click to go back to it. Folded by default, so the
                    // tool above keeps the room; it remembers being opened.
                    Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.separator }
                    Settings {
                        id: editorSettings
                        category: "editor"
                        property bool historyOpen: false
                    }
                    AbstractButton {
                        id: historyToggle
                        Layout.fillWidth: true
                        implicitHeight: 32
                        hoverEnabled: true
                        text: qsTr("History")
                        Accessible.role: Accessible.Button
                        // The open state as a state screen readers announce, not as a description. (A toggle's checked
                        // state: Accessible.expandable/expanded do not exist in Qt 6.10, and the window would not load.)
                        Accessible.checkable: true
                        Accessible.checked: editorSettings.historyOpen
                        onClicked: editorSettings.historyOpen = !editorSettings.historyOpen
                        background: Rectangle { color: historyToggle.hovered ? Qt.rgba(Theme.text.r, Theme.text.g, Theme.text.b, 0.05) : "transparent" }
                        contentItem: RowLayout {
                            spacing: Theme.spacingS
                            Label {
                                textFormat: Text.PlainText
                                Layout.leftMargin: Theme.margin
                                text: historyToggle.text
                                font: Theme.captionFont
                                color: Theme.secondaryText
                            }
                            Label {
                                Layout.fillWidth: true
                                text: editorModel.history.length > 0 ? qsTr("%n step(s)", "", editorModel.history.length) : ""
                                font: Theme.smallFont
                                color: Theme.tertiaryText
                            }
                            Icon {
                                Layout.rightMargin: Theme.margin
                                iconId: "back"
                                mirrorInRtl: false
                                rotation: editorSettings.historyOpen ? 90 : -90
                                size: 12
                                color: Theme.secondaryText
                            }
                        }
                    }
                    ListView {
                        id: historyList
                        Layout.fillWidth: true
                        Layout.preferredHeight: 116
                        Layout.minimumHeight: 116
                        Layout.bottomMargin: Theme.spacingXs
                        visible: editorSettings.historyOpen
                        clip: true
                        model: editorModel.history
                        currentIndex: editorModel.historyIndex
                        onCountChanged: positionViewAtEnd()
                        delegate: ItemDelegate {
                            required property int index
                            required property string modelData
                            width: historyList.width
                            height: 26
                            focusPolicy: Qt.StrongFocus // d8-quality: the history is reachable by Tab
                            highlighted: index === editorModel.historyIndex
                            opacity: index > editorModel.historyIndex ? 0.5 : 1
                            text: ({
                                exposure: qsTr("Exposure"), brightness: qsTr("Brightness"), contrast: qsTr("Contrast"),
                                highlights: qsTr("Highlights"), shadows: qsTr("Shadows"), saturation: qsTr("Saturation"),
                                vibrance: qsTr("Vibrance"), warmth: qsTr("Warmth"), tint: qsTr("Tint"), sharpness: qsTr("Sharpness"),
                                vignette: qsTr("Vignette"), noiseReduction: qsTr("Noise Reduction"),
                                colorNoiseReduction: qsTr("Color Noise"), straighten: qsTr("Straighten")
                            //: Entry in the edit history: a change of the colour mixer
                            })[modelData] || (modelData.startsWith("mixer.") ? qsTr("Color")
                                              : modelData.startsWith("mask.") ? qsTr("Mask")
                                              : modelData.startsWith("raw.") ? qsTr("RAW") : modelData)
                            font: Theme.smallFont
                            onClicked: editorModel.jumpTo(index)
                        }
                    }
                }
            }
        }
    }

    Shortcut { sequences: [StandardKey.Undo]; onActivated: editorModel.undo() }
    Shortcut { sequences: [StandardKey.Redo, "Ctrl+Shift+Z"]; onActivated: editorModel.redo() }
    Shortcut { sequence: "Escape"; onActivated: editor.cancel() }

    // Before/after while \ is held.
    Keys.onPressed: event => {
        if (event.key === Qt.Key_Backslash && !event.isAutoRepeat) {
            editorModel.showOriginal = true
            event.accepted = true
        }
    }
    Keys.onReleased: event => {
        if (event.key === Qt.Key_Backslash && !event.isAutoRepeat) {
            editorModel.showOriginal = false
            event.accepted = true
        }
    }

    Dialog {
        id: discardDialog
        anchors.centerIn: parent
        modal: true
        title: qsTr("Discard your changes?")
        standardButtons: Dialog.Cancel | Dialog.Discard
        Label { text: qsTr("The changes you made to this photo will be lost.") }
        onDiscarded: { close(); editor.closed(false, "") }
    }
    Dialog {
        id: newerDialog
        anchors.centerIn: parent
        modal: true
        title: qsTr("Replace the newer edit?")
        standardButtons: Dialog.Cancel | Dialog.Save
        Label {
            width: 380
            wrapMode: Text.Wrap
            text: qsTr("This photo was edited with a newer version of Nextcloud Photos. Saving replaces that edit with yours.")
        }
        onAccepted: editorModel.save()
    }
    Dialog {
        id: applyDialog
        anchors.centerIn: parent
        modal: true
        title: qsTr("Apply edits to the file?")
        standardButtons: Dialog.Cancel | Dialog.Ok
        Label {
            width: 400
            wrapMode: Text.Wrap
            text: qsTr("The edited photo replaces the file in your Nextcloud, so apps that do not know edits show it too. The original is kept as the file version “Original (Nextcloud Photos)” and can be restored.")
        }
        onAccepted: {
            editor.pendingAction = "apply"
            editorModel.save()
        }
    }
    Dialog {
        id: restoreDialog
        anchors.centerIn: parent
        modal: true
        title: qsTr("Restore the original?")
        standardButtons: Dialog.Cancel | Dialog.Ok
        Label {
            width: 400
            wrapMode: Text.Wrap
            text: qsTr("The file version “Original (Nextcloud Photos)” becomes the file again. The edited picture stays as a version.")
        }
        onAccepted: {
            App.session.edits.restoreOriginal(editor.fileId)
            editor.closed(false, "")
        }
    }

    Component.onCompleted: forceActiveFocus()
}
