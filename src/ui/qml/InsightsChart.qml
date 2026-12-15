// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

/// A chart of Insights (Apple §16.5.1), drawn with plain rectangles: ranked horizontal bars (cameras, lenses, keeper
/// rates; six, then "Show All") or columns on a scale (focal lengths, apertures, ISO, shutter speeds, hours). Every bar
/// is a button that opens its photos; a hovered bar shows its count.
ColumnLayout {
    id: chart

    /// [{label, filter, count}] (keeper rates also {total, rate}).
    property var bars: []
    /// "ranked", "columns" or "rates".
    property string kind: "ranked"
    property int limit: 6
    property bool showAll: false
    signal barClicked(string filter, string label)

    readonly property int maximum: {
        let m = 1
        for (let i = 0; i < bars.length; ++i)
            m = Math.max(m, bars[i].count)
        return m
    }
    readonly property var shown: kind === "columns" || showAll ? bars : bars.slice(0, limit)

    spacing: Theme.spacingS
    Layout.fillWidth: true

    // Ranked bars: the label, the bar, the count.
    Repeater {
        model: chart.kind !== "columns" ? chart.shown : []
        delegate: AbstractButton {
            id: row
            required property var modelData
            Layout.fillWidth: true
            implicitHeight: 26
            hoverEnabled: true
            text: modelData.label
            Accessible.name: chart.kind === "rates" ? qsTr("%1: %2 % keepers, %3 of %4").arg(modelData.label)
                                                      .arg(Math.round(modelData.rate * 100)).arg(modelData.count).arg(modelData.total)
                                                    : qsTr("%1: %n photo(s)", "", modelData.count).arg(modelData.label)
            onClicked: chart.barClicked(modelData.filter, chart.kind === "rates" ? qsTr("Keepers: %1").arg(modelData.label) : modelData.label)
            contentItem: RowLayout {
                spacing: Theme.spacingL
                Label {
                    textFormat: Text.PlainText
                    Layout.preferredWidth: Math.min(220, chart.width * 0.38)
                    text: row.modelData.label
                    elide: Text.ElideRight
                    color: row.hovered ? Theme.accent : Theme.text
                }
                Item {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Rectangle {
                        anchors.verticalCenter: parent.verticalCenter
                        height: 14
                        radius: 3
                        width: Math.max(3, parent.width * (chart.kind === "rates" ? row.modelData.rate : row.modelData.count / chart.maximum))
                        color: row.hovered ? Qt.lighter(Theme.accent, 1.15) : Theme.accent
                    }
                }
                Label {
                    textFormat: Text.PlainText
                    Layout.preferredWidth: chart.kind === "rates" ? 110 : 60
                    horizontalAlignment: Text.AlignRight
                    text: chart.kind === "rates" ? qsTr("%1 % · %2 of %3").arg(Math.round(row.modelData.rate * 100)).arg(row.modelData.count).arg(row.modelData.total)
                                                 : row.modelData.count.toLocaleString(Qt.locale(), "f", 0)
                    color: Theme.secondaryText
                    font: Theme.smallFont
                }
            }
        }
    }
    Button {
        visible: chart.kind !== "columns" && chart.bars.length > chart.limit
        flat: true
        text: chart.showAll ? qsTr("Show Fewer") : qsTr("Show All (%1)").arg(chart.bars.length)
        onClicked: chart.showAll = !chart.showAll
    }

    // Columns on a scale.
    Item {
        visible: chart.kind === "columns"
        Layout.fillWidth: true
        implicitHeight: 150
        RowLayout {
            anchors.fill: parent
            spacing: 3
            Repeater {
                model: chart.kind === "columns" ? chart.shown : []
                delegate: AbstractButton {
                    id: column
                    required property var modelData
                    required property int index
                    // Equal columns whatever their labels.
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.preferredWidth: 1
                    Layout.minimumWidth: 1
                    Layout.maximumWidth: 56
                    hoverEnabled: true
                    enabled: modelData.count > 0
                    text: modelData.label
                    Accessible.name: qsTr("%1: %n photo(s)", "", modelData.count).arg(modelData.label)
                    onClicked: chart.barClicked(modelData.filter, modelData.label)
                    ToolTip.visible: hovered
                    ToolTip.delay: 200
                    ToolTip.text: qsTr("%1: %n photo(s)", "", modelData.count).arg(modelData.label)
                    contentItem: ColumnLayout {
                        spacing: Theme.spacingXs
                        Item {
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            Rectangle {
                                anchors.bottom: parent.bottom
                                anchors.horizontalCenter: parent.horizontalCenter
                                width: parent.width * 0.8
                                height: column.modelData.count > 0 ? Math.max(2, parent.height * column.modelData.count / chart.maximum) : 1
                                radius: 2
                                color: column.modelData.count === 0 ? Theme.separator : column.hovered ? Qt.lighter(Theme.accent, 1.15) : Theme.accent
                            }
                        }
                        Label {
                            textFormat: Text.PlainText
                            Layout.fillWidth: true
                            Layout.preferredWidth: 1
                            horizontalAlignment: Text.AlignHCenter
                            // Many columns: every third label (the others are in the tooltip).
                            text: chart.bars.length > 12 && column.index % 3 !== 0 ? "" : column.modelData.label
                            font: Theme.smallFont
                            color: Theme.secondaryText
                            // Wider than its column on purpose: only every third column has one.
                            elide: Text.ElideNone
                        }
                    }
                }
            }
        }
    }
}
