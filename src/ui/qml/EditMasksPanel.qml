// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos

/// The Masks tool (SPEC §7.15, EDIT-FORMAT §4.6; Apple MasksPanel): adjustments of the subject, the background, the
/// sky or the people, found on this computer each time the photo is drawn. A mask this computer cannot find stays in
/// the edit (it shows on devices that can) and says so.
ScrollView {
    id: panel

    required property var model
    property int selected: 0

    readonly property var targets: ["subject", "background", "sky", "people"]
    //: A mask in the photo editor: the main subject of the picture
    readonly property var titles: ({ subject: qsTr("Subject"), background: qsTr("Background"), sky: qsTr("Sky"), people: qsTr("People") })

    function title(mask) {
        return mask.inverted ? qsTr("Not %1").arg(titles[mask.target]) : titles[mask.target]
    }
    function statusText(mask) {
        switch (mask.status) {
        case "unavailable": return qsTr("Not available on this computer: it cannot find this in photos. The mask stays in the edit and works on devices that can.")
        case "none": return mask.target === "sky" ? qsTr("No sky found in this photo.") : mask.target === "people" ? qsTr("No people found in this photo.") : qsTr("No subject found in this photo.")
        case "finding": return qsTr("Looking…")
        default: return ""
        }
    }

    contentWidth: availableWidth
    clip: true

    ColumnLayout {
        width: panel.availableWidth - 2 * Theme.margin
        x: Theme.margin
        spacing: Theme.spacingM

        Label { text: qsTr("Add a Mask"); font: Theme.captionFont; color: Theme.secondaryText; Layout.topMargin: Theme.spacingXs }
        GridLayout {
            Layout.fillWidth: true
            columns: 2
            columnSpacing: Theme.spacingS
            rowSpacing: Theme.spacingS
            Repeater {
                model: panel.targets
                Button {
                    required property string modelData
                    Layout.fillWidth: true
                    text: panel.titles[modelData]
                    enabled: panel.model.masks.length < 8
                    onClicked: {
                        panel.model.addMask(modelData)
                        panel.selected = panel.model.masks.length - 1
                    }
                    ToolTip.visible: hovered && !panel.model.canFindMask(modelData)
                    ToolTip.text: qsTr("Not available on this computer")
                }
            }
        }
        Label {
            Layout.fillWidth: true
            visible: !panel.model.canFindMask("subject")
            wrapMode: Text.Wrap
            font: Theme.smallFont
            color: Theme.secondaryText
            text: qsTr("Subject, background and people need the system's image segmentation, which this computer does not offer. The sky works everywhere.")
        }

        Repeater {
            model: panel.model.masks
            delegate: Rectangle {
                id: card
                required property var modelData
                required property int index
                readonly property bool open: panel.selected === index
                Layout.fillWidth: true
                implicitHeight: content.implicitHeight + 16
                radius: Theme.radius
                color: card.open ? Theme.selectionFill : "transparent"
                border.width: 1
                border.color: Theme.separator
                ColumnLayout {
                    id: content
                    x: 8
                    y: 8
                    width: parent.width - 16
                    spacing: Theme.spacingXs
                    RowLayout {
                        Layout.fillWidth: true
                        TextLineButton {
                            Layout.fillWidth: true
                            text: panel.title(card.modelData)
                            color: Theme.text
                            font.pixelSize: Application.font.pixelSize
                            font.bold: true
                            Accessible.description: panel.selected === card.index ? qsTr("Selected") : qsTr("Selects this mask")
                            onClicked: panel.selected = card.index
                        }
                        CheckBox {
                            text: qsTr("Invert")
                            checked: card.modelData.inverted
                            onToggled: panel.model.setMaskInverted(card.index, checked)
                        }
                        IconToolButton {
                            iconId: "trash"
                            text: qsTr("Remove Mask")
                            display: AbstractButton.IconOnly
                            onClicked: panel.model.removeMask(card.index)
                            ToolTip.visible: hovered || visualFocus
                            ToolTip.text: text
                        }
                    }
                    Label {
                        textFormat: Text.PlainText
                        Layout.fillWidth: true
                        visible: text.length > 0
                        text: panel.statusText(card.modelData)
                        wrapMode: Text.Wrap
                        font: Theme.smallFont
                        color: Theme.secondaryText
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        visible: card.open
                        spacing: Theme.spacingXs
                        readonly property string prefix: "mask." + card.index + "."
                        EditorSlider { model: panel.model; name: parent.prefix + "exposure"; label: qsTr("Exposure"); from: -2; to: 2 }
                        EditorSlider { model: panel.model; name: parent.prefix + "brightness"; label: qsTr("Brightness"); from: -0.5; to: 0.5 }
                        EditorSlider { model: panel.model; name: parent.prefix + "contrast"; label: qsTr("Contrast"); from: 0.5; to: 1.5; neutral: 1 }
                        EditorSlider { model: panel.model; name: parent.prefix + "highlights"; label: qsTr("Highlights"); from: 0; to: 1; neutral: 1 }
                        EditorSlider { model: panel.model; name: parent.prefix + "shadows"; label: qsTr("Shadows"); from: -1; to: 1 }
                        EditorSlider { model: panel.model; name: parent.prefix + "saturation"; label: qsTr("Saturation"); from: 0; to: 2; neutral: 1 }
                        EditorSlider { model: panel.model; name: parent.prefix + "vibrance"; label: qsTr("Vibrance"); from: -1; to: 1 }
                        EditorSlider { model: panel.model; name: parent.prefix + "warmth"; label: qsTr("Warmth"); from: -1; to: 1 }
                        EditorSlider { model: panel.model; name: parent.prefix + "tint"; label: qsTr("Tint"); from: -1; to: 1 }
                        EditorSlider { model: panel.model; name: parent.prefix + "sharpness"; label: qsTr("Sharpness"); from: 0; to: 2 }
                    }
                }
            }
        }
        Label {
            Layout.fillWidth: true
            visible: panel.model.masks.length === 0
            wrapMode: Text.Wrap
            color: Theme.secondaryText
            text: qsTr("A mask changes only part of the photo, such as the sky.")
        }
        Item { implicitHeight: 8 }
    }
}
