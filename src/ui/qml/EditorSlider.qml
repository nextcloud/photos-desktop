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

    readonly property real current: (model.revision, model.value(name))
    readonly property real span: Math.max(to - neutral, neutral - from, 0.0001)

    spacing: 0
    Layout.fillWidth: true

    RowLayout {
        Layout.fillWidth: true
        Label {
            Layout.fillWidth: true
            text: row.label
            elide: Text.ElideRight
            TapHandler {
                onDoubleTapped: row.model.resetValue(row.name, row.label)
            }
        }
        Label {
            text: {
                if (!row.isSet && row.unsetText.length > 0)
                    return row.unsetText
                if (row.unit === "K")
                    return Math.round(row.current) + " K"
                if (row.unit === "°")
                    return (row.current > 0 ? "+" : "") + row.current.toFixed(1) + "°"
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
    }
}
