// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// Clean up's "Similar shots" (Apple §19.3, SPEC-2026-11-27 §7.1 row §15.5): series of shots of one scene with the best shot
/// suggested to keep (a favourite, else the sharpest, else the middle one); a click on another shot keeps that one.
/// Copies of one shot (RAW + JPEG) are kept or deleted together; exact copies stay with Duplicates.
ColumnLayout {
    id: section

    property alias model: shots
    /// Shots chosen instead of the suggested one: group id → shot index.
    property var keepChoice: ({})
    signal deleteRequested(var ids, real bytes)

    readonly property string summary: shots.loading && shots.groups.length === 0 ? qsTr("Looking…")
        : shots.groups.length > 0 ? qsTr("%n series of similar shots", "", shots.groups.length) + " · "
                                    + qsTr("%1 can be freed").arg(App.formatBytes(plan.bytes))
        : shots.analysed < shots.total ? qsTr("Comparing photos: %1 of %2").arg(shots.analysed).arg(shots.total)
        : qsTr("No series of similar shots")

    function keptShot(group) {
        const chosen = keepChoice[group.id]
        if (chosen !== undefined)
            return chosen
        for (let i = 0; i < group.items.length; ++i)
            if (group.items[i].fileId === group.best) return group.items[i].shot
        return 0
    }
    function deletions() {
        const ids = []
        let bytes = 0
        shots.groups.forEach(group => {
            const kept = keptShot(group)
            group.items.forEach(item => { if (item.shot !== kept && item.canDelete) { ids.push(item.fileId); bytes += item.size } })
        })
        return { ids: ids, bytes: bytes }
    }
    readonly property var plan: { void keepChoice; void shots.groups; return deletions() }

    spacing: Theme.spacingXl
    Layout.fillWidth: true

    SimilarShotsModel {
        id: shots
        session: App.session
    }

    Label {
        textFormat: Text.PlainText
        visible: shots.analysed < shots.total
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        color: Theme.secondaryText
        font: Theme.smallFont
        text: qsTr("Photos are compared on this computer from their previews (%1 of %2 so far); more series may appear.")
              .arg(shots.analysed).arg(shots.total)
    }

    Repeater {
        model: shots.groups
        delegate: ColumnLayout {
            id: groupView
            required property var modelData
            readonly property int kept: { void section.keepChoice; return section.keptShot(modelData) }
            Layout.fillWidth: true
            spacing: Theme.spacingS
            Label {
                textFormat: Text.PlainText
                text: qsTr("%n shot(s)", "", groupView.modelData.shots.length) + " · " + App.formatBytes(groupView.modelData.bytes)
                      + " · " + qsTr("Suggested: %1").arg(groupView.modelData.reason)
                color: Theme.secondaryText
                font: Theme.smallFont
            }
            Flow {
                Layout.fillWidth: true
                spacing: Theme.spacingXl
                Repeater {
                    model: groupView.modelData.items
                    delegate: SelectableTile {
                        required property var modelData
                        width: 150
                        height: 150 + 44
                        source: modelData.preview
                        title: modelData.name
                        subtitle: App.formatBytes(modelData.size)
                        selected: modelData.shot === groupView.kept
                        //: Badge on the photo of a series that is kept (the others can be deleted)
                        badge: modelData.shot === groupView.kept ? qsTr("Keep") : modelData.canDelete ? qsTr("Delete") : qsTr("Can't delete")
                        onClicked: {
                            const next = Object.assign({}, section.keepChoice)
                            next[groupView.modelData.id] = modelData.shot
                            section.keepChoice = next
                        }
                    }
                }
            }
        }
    }
    RowLayout {
        visible: shots.groups.length > 0
        spacing: Theme.spacingM
        Button {
            text: qsTr("Delete %n Other Shot(s)…", "", section.plan.ids.length) + " (" + App.formatBytes(section.plan.bytes) + ")"
            enabled: section.plan.ids.length > 0
            onClicked: section.deleteRequested(section.plan.ids, section.plan.bytes)
        }
        Button {
            text: qsTr("Compare Again")
            enabled: !shots.loading
            onClicked: shots.reload()
        }
    }
}
