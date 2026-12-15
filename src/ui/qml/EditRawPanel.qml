// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos

/// The RAW tool (SPEC §7.15, EDIT-FORMAT §3.2 `raw`): how a camera RAW is developed — exposure on top of the camera's,
/// white balance, highlight recovery, shadows, noise and detail. Unset values keep what the camera recorded.
ScrollView {
    id: panel

    required property var model

    contentWidth: availableWidth
    clip: true

    ColumnLayout {
        width: panel.availableWidth - 2 * Theme.margin
        x: Theme.margin
        spacing: Theme.spacingS
        Item { implicitHeight: 4 }
        EditorSlider { model: panel.model; name: "raw.exposure"; label: qsTr("Exposure"); from: -2; to: 2; unit: "EV" } // d8-quality: in stops (1 showed as +50)
        Label { text: qsTr("White Balance"); font: Theme.captionFont; color: Theme.secondaryText; Layout.topMargin: Theme.spacingS }
        EditorSlider {
            model: panel.model; name: "raw.temperature"; label: qsTr("Temperature"); from: 2000; to: 12000; neutral: 5500; unit: "K"
            isSet: { void panel.model.revision; return panel.model.rawValueSet("raw.temperature") }
            unsetText: qsTr("As Shot")
        }
        EditorSlider {
            model: panel.model; name: "raw.tint"; label: qsTr("Tint"); from: -150; to: 150
            isSet: { void panel.model.revision; return panel.model.rawValueSet("raw.tint") }
            unsetText: qsTr("As Shot")
        }
        //: Slider group for RAW photos: exposure and tone curve
        Label { text: qsTr("Tone"); font: Theme.captionFont; color: Theme.secondaryText; Layout.topMargin: Theme.spacingS }
        Switch {
            text: qsTr("Recover Highlights")
            checked: panel.model.rawHighlightRecovery
            onToggled: panel.model.rawHighlightRecovery = checked
        }
        EditorSlider { model: panel.model; name: "raw.shadowBoost"; label: qsTr("Boost Shadows"); from: 0; to: 1 }
        //: Slider group for RAW photos: sharpening and noise reduction
        Label { text: qsTr("Detail"); font: Theme.captionFont; color: Theme.secondaryText; Layout.topMargin: Theme.spacingS }
        EditorSlider {
            model: panel.model; name: "raw.noiseReduction"; label: qsTr("Noise Reduction"); from: 0; to: 1
            isSet: { void panel.model.revision; return panel.model.rawValueSet("raw.noiseReduction") }
            unsetText: qsTr("Camera")
        }
        EditorSlider {
            model: panel.model; name: "raw.colorNoiseReduction"; label: qsTr("Color Noise"); from: 0; to: 1
            isSet: { void panel.model.revision; return panel.model.rawValueSet("raw.colorNoiseReduction") }
            unsetText: qsTr("Camera")
        }
        EditorSlider {
            //: Slider for RAW photos: how much fine detail is brought out
            model: panel.model; name: "raw.detail"; label: qsTr("Detail"); from: 0; to: 1
            isSet: { void panel.model.revision; return panel.model.rawValueSet("raw.detail") }
            unsetText: qsTr("Camera")
        }
        Label {
            Layout.fillWidth: true
            Layout.topMargin: Theme.spacingS
            wrapMode: Text.Wrap
            font: Theme.smallFont
            color: Theme.secondaryText
            text: qsTr("These settings develop the RAW file on this computer; while you edit, the preview shows them approximately. Double-click a name, or press Delete on its slider, to go back to the camera's value.")
        }
        Item { implicitHeight: 8 }
    }
}
