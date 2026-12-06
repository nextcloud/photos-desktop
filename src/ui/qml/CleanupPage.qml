// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// Utilities › Clean up (SPEC §7.21, Apple §19.3; Apple §19.3): one page that answers "how do I get space back?" —
/// identical copies, large videos, screenshots and screen recordings. Nothing is deleted before the user confirms.
Page {
    id: page
    readonly property var grid: null
    /// Copies the user chose to keep instead of the suggested one: set id → file id.
    property var keepChoice: ({})
    property var videoSelection: ({})
    property var screenshotSelection: ({})

    background: Rectangle { color: Theme.contentBackground }

    CleanupModel {
        id: cleanup
        session: App.session
        onChanged: if (!loading) { page.videoSelection = ({}); page.screenshotSelection = ({}) }
    }

    function keeperOf(set) {
        const chosen = keepChoice[set.id]
        if (chosen !== undefined)
            return chosen
        for (let i = 0; i < set.copies.length; ++i)
            if (set.copies[i].keep) return set.copies[i].fileId
        return set.copies[0].fileId
    }
    function duplicateDeletions() {
        const ids = []
        let bytes = 0
        cleanup.duplicates.forEach(set => {
            const keep = keeperOf(set)
            set.copies.forEach(copy => { if (copy.fileId !== keep && copy.canDelete) { ids.push(copy.fileId); bytes += copy.size } })
        })
        return { ids: ids, bytes: bytes }
    }
    function selected(list, selection) {
        const ids = []
        let bytes = 0
        list.forEach(item => { if (selection[item.fileId]) { ids.push(item.fileId); bytes += item.size } })
        return { ids: ids, bytes: bytes }
    }
    function toggle(selection, fileId) {
        const next = Object.assign({}, selection)
        if (next[fileId]) delete next[fileId]
        else next[fileId] = true
        return next
    }
    function all(list) {
        const next = {}
        list.forEach(item => next[item.fileId] = true)
        return next
    }
    function confirmDelete(ids, bytes) {
        if (ids.length === 0)
            return
        confirm.ids = ids
        confirm.bytes = bytes
        confirm.open()
    }

    /// Automation (screenshots, smoke tests): "state", "select-videos", "select-screenshots", "delete-duplicates".
    function automation(command) {
        switch (command) {
        case "state":
            return JSON.stringify({ loading: cleanup.loading, duplicates: cleanup.duplicates.length, copies: cleanup.duplicateCopies,
                                    videos: cleanup.largeVideos.length, screenshots: cleanup.screenshots.length, total: cleanup.totalBytes })
        case "select-videos": videoSelection = all(cleanup.largeVideos); return String(cleanup.largeVideos.length)
        case "select-screenshots": screenshotSelection = all(cleanup.screenshots); return String(cleanup.screenshots.length)
        case "delete-duplicates": { const plan = duplicateDeletions(); cleanup.deleteFiles(plan.ids); return String(plan.ids.length) }
        }
        return "unknown"
    }

    header: PageHeader {
        title: qsTr("Clean Up")
        // photographer: the similar shots count too (a file of a series may also be a large video: rare, counted twice).
        readonly property real freeable: cleanup.totalBytes + similarShots.plan.bytes
        subtitle: cleanup.loading && freeable === 0 ? qsTr("Looking…")
                 : freeable > 0 ? qsTr("Up to %1 can be freed").arg(App.formatBytes(freeable))
                 : qsTr("Nothing to clean up")
        HeaderButton {
            text: qsTr("Look Again")
            iconId: "refresh"
            enabled: !cleanup.loading
            onClicked: cleanup.reload()
        }
    }

    ScrollView {
        id: scroll
        anchors.fill: parent
        contentWidth: availableWidth

        ColumnLayout {
            width: scroll.availableWidth
            spacing: 18

            Item { implicitHeight: 4 }

            // Duplicates
            Section {
                iconId: "copy"
                title: qsTr("Duplicates")
                summary: cleanup.loading && cleanup.duplicates.length === 0 ? qsTr("Looking…")
                        : cleanup.duplicateCopies > 0
                          ? qsTr("%n set(s) of identical copies", "", cleanup.duplicates.length) + " · "
                            + qsTr("%1 can be freed").arg(App.formatBytes(cleanup.duplicateBytes))
                          : qsTr("No identical copies")
                bytes: cleanup.duplicateBytes
                Repeater {
                    model: cleanup.duplicates
                    delegate: ColumnLayout {
                        id: setView
                        required property var modelData
                        readonly property var keep: page.keeperOf(modelData)
                        Layout.fillWidth: true
                        spacing: Theme.spacingS
                        Label {
                            textFormat: Text.PlainText
                            text: qsTr("%n copies", "", setView.modelData.copies.length) + " · " + App.formatBytes(setView.modelData.wasted)
                            color: Theme.secondaryText
                            font: Theme.smallFont
                        }
                        Flow {
                            Layout.fillWidth: true
                            spacing: Theme.spacingXl
                            Repeater {
                                model: setView.modelData.copies
                                delegate: SelectableTile {
                                    required property var modelData
                                    width: 150
                                    height: 150 + 44
                                    source: modelData.preview
                                    title: modelData.name
                                    subtitle: modelData.folder
                                    showsVideo: modelData.isVideo
                                    selected: modelData.fileId === setView.keep
                                    badge: modelData.fileId === setView.keep ? (modelData.reason || qsTr("Keep")) + " · " + qsTr("Keep")
                                                                             : modelData.canDelete ? qsTr("Delete") : qsTr("Can't delete")
                                    onClicked: {
                                        const next = Object.assign({}, page.keepChoice)
                                        next[setView.modelData.id] = modelData.fileId
                                        page.keepChoice = next
                                    }
                                }
                            }
                        }
                    }
                }
                Button {
                    visible: cleanup.duplicateCopies > 0
                    readonly property var plan: page.duplicateDeletions()
                    text: qsTr("Delete %n Copies…", "", plan.ids.length) + " (" + App.formatBytes(plan.bytes) + ")"
                    enabled: plan.ids.length > 0
                    onClicked: page.confirmDelete(plan.ids, plan.bytes)
                }
            }

            // photographer: similar shots (series of one scene; classic fingerprints, SPEC-2026-11-27 §7.1 row §15.5).
            Section {
                iconId: "similar"
                title: qsTr("Similar Shots")
                summary: similarShots.summary
                bytes: similarShots.plan.bytes
                CullSimilarSection {
                    id: similarShots
                    onDeleteRequested: (ids, bytes) => page.confirmDelete(ids, bytes)
                }
            }

            // Large videos
            Section {
                iconId: "video"
                title: qsTr("Large Videos")
                summary: cleanup.largeVideos.length > 0
                         ? qsTr("%n video(s) over 100 MB", "", cleanup.largeVideos.length) + " · " + App.formatBytes(cleanup.largeVideoBytes)
                         : qsTr("No videos over 100 MB")
                bytes: cleanup.largeVideoBytes
                ItemFlow {
                    items: cleanup.largeVideos
                    selection: page.videoSelection
                    onToggled: fileId => page.videoSelection = page.toggle(page.videoSelection, fileId)
                }
                SelectionButtons {
                    items: cleanup.largeVideos
                    selection: page.videoSelection
                    onSelectAll: page.videoSelection = page.all(cleanup.largeVideos)
                    onDeleteSelected: { const s = page.selected(cleanup.largeVideos, page.videoSelection); page.confirmDelete(s.ids, s.bytes) }
                }
            }

            // Screenshots and screen recordings
            Section {
                iconId: "photo"
                title: qsTr("Screenshots and Screen Recordings")
                summary: cleanup.screenshots.length > 0
                         ? qsTr("%n item(s)", "", cleanup.screenshots.length) + " · " + App.formatBytes(cleanup.screenshotBytes)
                         : qsTr("No screenshots or screen recordings")
                bytes: cleanup.screenshotBytes
                ItemFlow {
                    items: cleanup.screenshots
                    selection: page.screenshotSelection
                    onToggled: fileId => page.screenshotSelection = page.toggle(page.screenshotSelection, fileId)
                }
                SelectionButtons {
                    items: cleanup.screenshots
                    selection: page.screenshotSelection
                    onSelectAll: page.screenshotSelection = page.all(cleanup.screenshots)
                    onDeleteSelected: { const s = page.selected(cleanup.screenshots, page.screenshotSelection); page.confirmDelete(s.ids, s.bytes) }
                }
            }

            Label {
                Layout.fillWidth: true
                Layout.leftMargin: Theme.margin
                Layout.rightMargin: Theme.margin
                Layout.bottomMargin: Theme.spacingXxl
                wrapMode: Text.Wrap
                color: Theme.tertiaryText
                font: Theme.smallFont
                text: qsTr("Nothing is deleted until you confirm. Deleting removes the files from your Nextcloud, so they are gone on all your devices.")
            }
        }
    }

    Dialog {
        id: confirm
        property var ids: []
        property real bytes: 0
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: qsTr("Delete %n item(s)?", "", ids.length)
        standardButtons: Dialog.Cancel | Dialog.Ok
        Label {
            textFormat: Text.PlainText
            width: 380
            wrapMode: Text.Wrap
            text: qsTr("%1 will be deleted from your Nextcloud.").arg(App.formatBytes(confirm.bytes)) + " "
                  + (App.session && App.session.features.trashbin
                     ? qsTr("Deleted items go to the trash bin, where they can be restored.")
                     : qsTr("Your server has no trash bin; this can't be undone."))
        }
        Component.onCompleted: { const ok = standardButton(Dialog.Ok); if (ok) ok.text = qsTr("Delete") }
        onAccepted: {
            cleanup.deleteFiles(ids)
            similarShots.model.reload() // photographer
            Notifier.showMessage(qsTr("Deleted %n item(s).", "", ids.length))
        }
    }

    component Section: Rectangle {
        id: section
        property string iconId
        property string title
        property string summary
        property real bytes: 0
        default property alias content: body.data
        Layout.fillWidth: true
        Layout.leftMargin: Theme.margin
        Layout.rightMargin: Theme.margin
        implicitHeight: column.implicitHeight + 28
        radius: Theme.cardRadius
        color: Theme.cardBackground
        border.color: Theme.separator
        // Explicitly, so the section's own items do not go into `content`.
        children: ColumnLayout {
            id: column
            anchors.fill: parent
            anchors.margins: 14
            spacing: Theme.spacingXl
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.spacingXl
                Icon { iconId: section.iconId; size: 22; color: Theme.accent }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 0
                    Label { textFormat: Text.PlainText; Layout.fillWidth: true; text: section.title; font: Theme.sectionFont; elide: Text.ElideRight }
                    Label { textFormat: Text.PlainText; Layout.fillWidth: true; text: section.summary; color: Theme.secondaryText; font: Theme.smallFont; elide: Text.ElideRight }
                }
                Label {
                    textFormat: Text.PlainText
                    visible: section.bytes > 0
                    text: App.formatBytes(section.bytes)
                    font: Theme.sectionFont
                }
            }
            ColumnLayout {
                id: body
                Layout.fillWidth: true
                spacing: Theme.spacingXl
            }
        }
    }

    component ItemFlow: Flow {
        id: flow
        property var items: []
        property var selection: ({})
        signal toggled(var fileId)
        Layout.fillWidth: true
        visible: items.length > 0
        spacing: Theme.spacingXl
        Repeater {
            model: flow.items
            delegate: SelectableTile {
                required property var modelData
                width: 150
                height: 150 + 44
                source: modelData.preview
                title: modelData.name
                subtitle: App.formatBytes(modelData.size) + " · " + modelData.folder
                showsVideo: modelData.isVideo
                selected: !!flow.selection[modelData.fileId]
                onClicked: flow.toggled(modelData.fileId)
            }
        }
    }

    component SelectionButtons: RowLayout {
        id: buttons
        property var items: []
        property var selection: ({})
        signal selectAll()
        signal deleteSelected()
        readonly property var chosen: page.selected(items, selection)
        visible: items.length > 0
        spacing: Theme.spacingM
        Button { text: qsTr("Select All"); onClicked: buttons.selectAll() }
        Button {
            text: qsTr("Delete %n Item(s)…", "", buttons.chosen.ids.length) + (buttons.chosen.ids.length > 0 ? " (" + App.formatBytes(buttons.chosen.bytes) + ")" : "")
            enabled: buttons.chosen.ids.length > 0
            onClicked: buttons.deleteSelected()
        }
    }
}
