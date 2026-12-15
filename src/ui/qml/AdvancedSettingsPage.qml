// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// Settings › Advanced (SPEC §4.5, §5.1.9): the diagnostics log and its export, and what the organisation manages.
ColumnLayout {
    id: page
    Layout.fillWidth: true
    Layout.leftMargin: Theme.margin
    Layout.rightMargin: Theme.margin
    spacing: Theme.spacingL

    property string lastExport: ""

    Label {
        text: qsTr("Advanced")
        font: Theme.headingFont
    }

    Label {
        Layout.topMargin: Theme.spacingXs
        text: qsTr("Diagnostics")
        font: Theme.sectionFont
    }
    Label {
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        color: Theme.secondaryText
        text: Diagnostics.available
              ? qsTr("The app keeps a small log on this computer to help find problems. Account names, server addresses, file names and passwords are removed before anything is written. It never leaves this computer unless you export it.")
              : qsTr("Your organisation has turned the diagnostics log off.")
    }
    Switch {
        text: qsTr("Keep log across restarts")
        enabled: Diagnostics.available
        checked: Diagnostics.available && Diagnostics.keepLog
        onToggled: Diagnostics.keepLog = checked
    }
    RowLayout {
        spacing: Theme.spacingM
        Button {
            text: qsTr("Export Diagnostics…")
            enabled: Diagnostics.available
            onClicked: saveDialog.open()
        }
        Label {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            visible: page.lastExport.length > 0
            text: page.lastExport
            color: Theme.secondaryText
            font: Theme.smallFont
            elide: Text.ElideMiddle
        }
    }

    Label {
        Layout.topMargin: Theme.spacingXl
        visible: !!App.policy.managed
        text: qsTr("Managed by your organisation")
        font: Theme.sectionFont
    }
    Repeater {
        model: App.policy.managed ? [
            [qsTr("Server"), App.policy.serverUrl],
            [qsTr("User name"), App.policy.username],
            [qsTr("One account only"), App.policy.disableMultiaccount ? qsTr("Yes") : ""],
            [qsTr("App lock required"), App.policy.enforcePasscodeLock ? qsTr("Yes") : ""],
            [qsTr("Diagnostics log"), App.policy.disableLog ? qsTr("Off") : ""],
            [qsTr("Backup"), App.policy.disableBackup ? qsTr("Off") : ""],
            [qsTr("Map tiles"), App.policy.mapTileUrl],
            [qsTr("Updates"), App.policy.disableUpdateCheck ? qsTr("Off") : App.policy.updateUrl] // packaging
        ].filter(row => row[1] && row[1].length > 0) : []
        delegate: RowLayout {
            id: rowDelegate
            required property var modelData
            Layout.fillWidth: true
            spacing: Theme.spacingXl
            Label { textFormat: Text.PlainText; text: rowDelegate.modelData[0]; color: Theme.secondaryText; Layout.preferredWidth: 150 }
            Label { textFormat: Text.PlainText; text: rowDelegate.modelData[1]; Layout.fillWidth: true; elide: Text.ElideMiddle }
        }
    }

    FileDialog {
        id: saveDialog
        title: qsTr("Export Diagnostics")
        fileMode: FileDialog.SaveFile
        defaultSuffix: "txt"
        nameFilters: [qsTr("Text files (*.txt)")]
        selectedFile: Diagnostics.suggestedFileName
        onAccepted: Diagnostics.exportTo(selectedFile.toString())
    }

    Connections {
        target: Diagnostics
        function onExported(ok, path) {
            page.lastExport = ok ? qsTr("Saved to %1").arg(path) : qsTr("Could not save the diagnostics.")
        }
    }
}
