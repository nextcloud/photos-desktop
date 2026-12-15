// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

/// media-finish: Settings › Backup / Uploads › Bandwidth (SPEC §7.17.2): a limit for uploads (manual uploads and the
/// backup) and one for downloads (offline files), each "No limit", "Automatic" (only on a metered connection) or a
/// value in KB/s.
ColumnLayout {
    id: root
    spacing: Theme.spacingS

    Label {
        text: qsTr("Bandwidth")
        font: Theme.sectionFont
        Layout.topMargin: Theme.spacingS
    }

    LimitRow {
        label: qsTr("Upload rate")
        mode: TransferLimits.uploadMode
        limit: TransferLimits.uploadLimit
        automatic: TransferLimits.automaticUploadLimit
        onModeChosen: value => TransferLimits.uploadMode = value
        onLimitChosen: value => TransferLimits.uploadLimit = value
    }
    LimitRow {
        label: qsTr("Download rate")
        mode: TransferLimits.downloadMode
        limit: TransferLimits.downloadLimit
        automatic: TransferLimits.automaticDownloadLimit
        onModeChosen: value => TransferLimits.downloadMode = value
        onLimitChosen: value => TransferLimits.downloadLimit = value
    }
    Label {
        textFormat: Text.PlainText
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        color: Theme.secondaryText
        font: Theme.smallFont
        text: qsTr("Applies to uploads, the backup and offline downloads; photos and videos you look at load at full speed.")
              + "\n" + TransferLimits.summary
    }

    component LimitRow: RowLayout {
        id: row
        property string label
        property string mode
        property int limit
        property int automatic
        signal modeChosen(string value)
        signal limitChosen(int value)
        spacing: Theme.spacingM
        Label { textFormat: Text.PlainText; text: row.label; color: Theme.secondaryText; Layout.preferredWidth: 110 }
        ComboBox {
            id: modeBox
            Accessible.name: row.label
            textRole: "text"
            valueRole: "value"
            model: [
                { value: "none", text: qsTr("No limit") },
                { value: "automatic", text: qsTr("Automatic") },
                { value: "limit", text: qsTr("Limit to") }
            ]
            currentIndex: Math.max(0, ["none", "automatic", "limit"].indexOf(row.mode))
            onActivated: row.modeChosen(currentValue)
            Layout.preferredWidth: 150
        }
        SpinBox {
            visible: row.mode === "limit"
            from: 10
            to: 100000
            stepSize: 50
            editable: true
            value: row.limit
            Accessible.name: qsTr("%1 in KB/s").arg(row.label)
            onValueModified: row.limitChosen(value)
        }
        Label {
            visible: row.mode === "limit"
            text: qsTr("KB/s")
        }
        Label {
            textFormat: Text.PlainText
            visible: row.mode === "automatic"
            color: Theme.secondaryText
            text: qsTr("%1 KB/s on metered connections").arg(Number(row.automatic).toLocaleString(Qt.locale(), "f", 0))
        }
        Item { Layout.fillWidth: true }
    }
}
