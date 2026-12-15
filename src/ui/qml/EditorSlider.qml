// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos

/// One adjustment of the editor: its name, how far it is from "unchanged" (−100…100), and a slider. A drag is one
/// undo step; a double click on the name sets it back.
ColumnLayout {
    id: row

    required property var model
    property string name
    property string label
    property real from: -1
    property real to: 1
    property real neutral: 0
    property string unit: ""
    /// edit2: a setting that can be "unset" (a RAW's camera values): shown as `unsetText` while `isSet` is false.
    property bool isSet: true
    property string unsetText: ""

    readonly property real current: { void model.revision; return model.value(name) }
    readonly property real span: Math.max(to - neutral, neutral - from, 0.0001)

    spacing: 0
    Layout.fillWidth: true

    RowLayout {
        Layout.fillWidth: true
        Label {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            text: row.label
            elide: Text.ElideRight
            // d8-quality: Delete or Backspace on the slider resets it too.
            property string a11yKeyboardAlternative: qsTr("Delete on the slider")
            TapHandler {
                onDoubleTapped: row.model.resetValue(row.name, row.label)
            }
        }
        Label {
            id: valueText
            textFormat: Text.PlainText
            text: {
                if (!row.isSet && row.unsetText.length > 0)
                    return row.unsetText
                if (row.unit === "K")
                    return Math.round(row.current) + " K"
                if (row.unit === "°")
                    return (row.current > 0 ? "+" : "") + row.current.toLocaleString(Qt.locale(), "f", 1) + "°"
                // d8-quality: exposure in stops ("+1.0 EV"), as cameras and RAW developers show it.
                if (row.unit === "EV")
                    return Math.abs(row.current) < 0.05 ? "0 EV" : (row.current > 0 ? "+" : "−") + Math.abs(row.current).toLocaleString(Qt.locale(), "f", 1) + " EV"
                const v = Math.round((row.current - row.neutral) / row.span * 100)
                return v === 0 ? "0" : (v > 0 ? "+" : "−") + Math.abs(v)
            }
            color: Math.abs(row.current - row.neutral) > 1e-9 ? Theme.text : Theme.secondaryText
            font: Theme.smallFont
        }
    }
    Slider {
        id: slider
        Layout.fillWidth: true
        // linux-polish: an adjustment that only goes one way from "unchanged" at its upper end (Highlights: 1 → 0)
        // starts at the left like the others, instead of sitting at the far right while showing 0.
        readonly property bool reversed: row.neutral === row.to && row.neutral !== row.from
        from: reversed ? row.to : row.from
        to: reversed ? row.from : row.to
        Accessible.name: row.label
        // d8-quality: what the label shows (+50, 5600 K) instead of the raw value; Delete resets as a double click does.
        Accessible.description: valueText.text
        Keys.onDeletePressed: row.model.resetValue(row.name, row.label)
        Keys.onPressed: event => { if (event.key === Qt.Key_Backspace) { row.model.resetValue(row.name, row.label); event.accepted = true } }
        onPressedChanged: {
            if (pressed)
                row.model.beginChange()
            else
                row.model.endChange(row.label)
        }
        onMoved: row.model.setValue(row.name, value)
        Binding on value {
            value: row.current
            when: !slider.pressed
        }
        // Where "unchanged" is on an adjustment that goes both ways (Exposure, Warmth): a small mark on the track, as
        // the fill of every platform's slider starts at the left end whatever the value.
        Rectangle {
            readonly property real fraction: (row.neutral - slider.from) / (slider.to - slider.from)
            visible: fraction > 0.001 && fraction < 0.999
            // The track's own coordinates (the handle's travel differs by at most half a handle at the ends; neutral
            // is the middle on every two-way adjustment).
            x: Math.round(slider.width / 2 + (fraction - 0.5) * (slider.width - slider.leftPadding - slider.rightPadding) - width / 2)
            y: Math.round(slider.height / 2 + 5)
            z: -1
            width: 2
            height: 5
            radius: 1
            color: Theme.secondaryText
            opacity: 0.6
        }
    }
}
