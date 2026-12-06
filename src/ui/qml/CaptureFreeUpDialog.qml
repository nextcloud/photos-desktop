// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// "Remove Backed-Up Photos from This Computer" (SPEC-2026-11-27 §8.1.6): how many photos and how much space, from which folders
/// and devices; photos of the last 30 days only when chosen. Each file is checked on the server right before it goes
/// to the trash.
Dialog {
    id: dialog

    readonly property var plan: Backup.freeUpPlan
    readonly property bool loading: !!plan.loading
    readonly property int count: includeRecent.checked ? (plan.count || 0) : (plan.olderCount || 0)
    readonly property real bytes: includeRecent.checked ? (plan.bytes || 0) : (plan.olderBytes || 0)
    property alias includeRecentChecked: includeRecent.checked
    readonly property string trashName: Theme.isWindows ? qsTr("Recycle Bin") : qsTr("Trash")

    modal: true
    anchors.centerIn: parent
    width: Math.min(480, parent ? parent.width - 48 : 480)
    title: Theme.isMac ? qsTr("Remove Backed-Up Photos from This Mac?") : qsTr("Remove Backed-Up Photos from This Computer?")

    onOpened: {
        includeRecent.checked = false
        Backup.prepareFreeUp()
    }
    onAccepted: Backup.freeUp(includeRecent.checked)

    ColumnLayout {
        anchors.fill: parent
        spacing: Theme.spacingXl

        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.spacingXl
            Rectangle {
                implicitWidth: 44
                implicitHeight: 44
                radius: 10
                color: Qt.rgba(Theme.accent.r, Theme.accent.g, Theme.accent.b, 0.14)
                Icon { anchors.centerIn: parent; iconId: "free-up"; size: 22; color: Theme.accent }
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2
                Label {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    font: Theme.sectionFont
                    wrapMode: Text.Wrap
                    text: dialog.loading ? qsTr("Looking for backed-up photos…")
                                         : dialog.count === 0 ? qsTr("Nothing to remove")
                                                              : qsTr("%n photo(s) · %1", "", dialog.count).arg(App.formatBytes(dialog.bytes))
                }
                Label {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: Theme.secondaryText
                    font: Theme.smallFont
                    visible: (dialog.plan.sources || []).length > 0
                    text: qsTr("From: %1").arg((dialog.plan.sources || []).join(", "))
                }
            }
            BusyIndicator { running: dialog.loading || Backup.freeUpBusy; visible: running; implicitWidth: 28; implicitHeight: 28 }
        }

        Label {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: qsTr("These photos and videos are on your Nextcloud. They are moved to the %1, so you can still get them back there. Each one is checked on your server first; anything that is not there exactly as on this computer stays.").arg(dialog.trashName)
        }

        CheckBox {
            id: includeRecent
            enabled: (dialog.plan.recentCount || 0) > 0
            text: (dialog.plan.recentCount || 0) > 0
                  ? qsTr("Also remove photos from the last 30 days (%n · %1)", "", dialog.plan.recentCount).arg(App.formatBytes(dialog.plan.recentBytes || 0))
                  : qsTr("Photos from the last 30 days are kept")
        }

        Label {
            Layout.fillWidth: true
            visible: !dialog.loading && (dialog.plan.sources || []).length === 0
            wrapMode: Text.Wrap
            color: Theme.secondaryText
            font: Theme.smallFont
            text: qsTr("Turn on “May be cleaned up” for a folder in Settings › Backup, or plug in a camera or card, to free up space.")
        }
    }

    footer: DialogButtonBox {
        Button {
            text: qsTr("Move to %1").arg(dialog.trashName)
            enabled: !dialog.loading && !Backup.freeUpBusy && dialog.count > 0
            DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
        }
        Button {
            text: qsTr("Cancel")
            DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
        }
    }
}
