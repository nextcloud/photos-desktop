// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// The window-wide parts of the photographer features (SPEC-2026-11-27 §7.1 rows §15.2, §15.5, §16.5): ratings and flags with
/// their keys and commands, the culling view and Compare over the window, "Show Similar", "Edit in…" with the photos
/// open in other apps, and the confirmation in the middle. One instance in the main window (`window.cull`).
Item {
    id: cull

    readonly property alias actions: cullActions
    readonly property alias editors: editorsModel
    readonly property bool cullingViewOpen: cullView.active
    readonly property bool compareOpen: compareView.active

    // MARK: Commands (menus, toolbars, shortcuts)
    readonly property Action cullingViewAction: Action {
        text: qsTr("Culling View")
        icon.name: Theme.iconName("culling")
        icon.source: Theme.iconSource("culling")
        shortcut: Theme.isMac ? "Alt+Ctrl+L" : "Ctrl+Alt+L"
        enabled: !!window.activeGrid && !!window.activeGrid.model && window.activeGrid.model.count > 0 && !cull.busy
        onTriggered: cull.openCullingView()
    }
    readonly property Action compareAction: Action {
        text: qsTr("Compare")
        icon.name: Theme.iconName("compare")
        icon.source: Theme.iconSource("compare")
        enabled: window.selectionCount >= 2 && window.selectionCount <= 4 && !cull.busy
        onTriggered: cull.openCompare(window.activeGrid.selectedFileIds())
    }
    readonly property Action showSimilarAction: Action {
        text: qsTr("Show Similar")
        icon.name: Theme.iconName("similar")
        icon.source: Theme.iconSource("similar")
        enabled: cull.photoTarget() !== 0
        onTriggered: cull.showSimilar(cull.photoTarget())
    }
    readonly property Action undoAction: Action {
        text: cullActions.undoText
        shortcut: StandardKey.Undo
        enabled: cullActions.canUndo && !editorLoader.active
        onTriggered: cullActions.undo()
    }
    readonly property Action autoAdvanceAction: Action {
        text: qsTr("Auto-Advance")
        checkable: true
        checked: cullActions.autoAdvance
        onTriggered: cullActions.autoAdvance = !cullActions.autoAdvance
    }
    readonly property Action deleteRejectedAction: Action {
        text: qsTr("Delete Rejected…")
        enabled: !!App.session
        onTriggered: cull.confirmDeleteRejected()
    }
    readonly property Action insightsAction: Action {
        text: qsTr("Insights")
        icon.name: Theme.iconName("insights")
        icon.source: Theme.iconSource("insights")
        enabled: !!App.session
        onTriggered: window.navigate("insights")
    }
    readonly property bool busy: cullView.active || compareView.active

    /// The photos the commands act on: the culling view's, the viewer's, or the grid's selection.
    function targets() {
        if (cullView.active && cullView.item)
            return cullView.item.currentFileId ? [cullView.item.currentFileId] : []
        if (window.viewerActive && viewer.item)
            return viewer.item.currentFileId ? [viewer.item.currentFileId] : []
        return window.activeGrid && window.selectionCount > 0 ? window.activeGrid.selectedFileIds() : []
    }
    /// One photo (not a video) for "Show Similar" and "Edit in…", or 0.
    function photoTarget() {
        if (window.viewerActive && viewer.item)
            return viewer.item.currentFileId && !viewer.item.isVideo ? viewer.item.currentFileId : 0
        if (!window.activeGrid || window.selectionCount !== 1 || !window.activeGrid.model)
            return 0
        const entry = window.activeGrid.model.get(window.activeGrid.selectedIndices()[0])
        return entry.isVideo ? 0 : entry.fileId
    }
    function rate(ids, stars) { if (ids.length > 0) cullActions.rate(ids, stars) }
    function flag(ids, name) { if (ids.length > 0) cullActions.flag(ids, name) }
    function feedback(text) { hud.show(text) }

    /// The grid's culling keys (Apple §15.2): P X U 0–5 on the selection, then the next photo with auto-advance; C
    /// compares 2–4 selected photos. True when the key was used.
    function gridKey(event, grid) {
        if (!grid || grid.selectionCount === 0 || !App.session)
            return false
        if (cullActions.isCullingKey(event.text, event.modifiers)) {
            const indices = grid.selectedIndices()
            if (!cullActions.key(grid.selectedFileIds(), event.text))
                return false
            if (cullActions.autoAdvance && indices.length === 1 && grid.model && indices[0] < grid.model.count - 1) {
                grid.selectIndex(indices[0] + 1)
                grid.ensureVisible(indices[0] + 1)
            }
            return true
        }
        if ((event.text === "c" || event.text === "C") && !(event.modifiers & (Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier))
                && grid.selectionCount >= 2 && grid.selectionCount <= 4) {
            openCompare(grid.selectedFileIds())
            return true
        }
        return false
    }
    /// The viewer's culling keys: the photo shown, then the next one with auto-advance.
    function viewerKey(event, viewerItem) {
        if (!viewerItem || !viewerItem.currentFileId || !cullActions.isCullingKey(event.text, event.modifiers))
            return false
        if (!cullActions.key([viewerItem.currentFileId], event.text))
            return false
        if (cullActions.autoAdvance)
            viewerAdvance.restart()
        return true
    }
    Timer { id: viewerAdvance; interval: 160; onTriggered: if (viewer.item) viewer.item.next() }

    /// Image ▸ Culling View: several selected photos are culled on their own, else the whole grid from the selected
    /// (or first) photo (Apple §16.5.2).
    function openCullingView() {
        const grid = window.activeGrid
        if (!grid || !grid.model)
            return
        if (window.viewerActive)
            window.closeViewer()
        cullView.sourceGrid = grid
        if (grid.selectionCount >= 2) {
            selectionModel.key = grid.selectedFileIds().join(",")
            cullView.model = selectionModel
            cullView.startIndex = 0
        } else {
            cullView.model = grid.model
            cullView.startIndex = Math.max(0, grid.selectionCount === 1 ? grid.selectedIndices()[0] : grid.currentIndex)
        }
        cullView.active = true
    }
    function closeCullingView(fileId) {
        cullView.active = false
        const grid = cullView.sourceGrid
        if (grid && grid.model) {
            // The grid follows: the photo seen last is selected.
            const index = grid.model.indexOf(fileId)
            if (index >= 0) {
                grid.selectIndex(index)
                grid.ensureVisible(index)
            }
            grid.forceActiveFocus()
        }
    }
    function openCompare(ids) {
        if (ids.length < 2)
            return
        compareView.fileIds = ids.slice(0, 4)
        compareView.active = true
    }
    function showSimilar(fileId) {
        if (!fileId)
            return
        if (window.viewerActive)
            window.closeViewer()
        window.navigate("similar", { fileId: fileId })
    }
    function editIn(fileId, editorId) {
        if (!fileId)
            return
        editorsModel.edit(fileId, editorId)
        window.showMessage(qsTr("Opening the original…"))
    }
    function confirmDeleteRejected() {
        deleteRejectedDialog.fileIds = cullActions.rejectedFiles()
        deleteRejectedDialog.open()
    }

    /// Automation (screenshots, smoke tests): see `cull …` in Main.qml.
    function automation(argument) {
        const parts = argument.split(" ")
        const rest = parts.slice(1).join(" ")
        switch (parts[0]) {
        case "key": {
            // "key <text>": the key on the grid's selection (or the viewer's photo).
            const event = { text: rest, modifiers: 0 }
            if (cullView.active && cullView.item) return cullView.item.automation("key " + rest)
            if (compareView.active && compareView.item) return compareView.item.automation("key " + rest)
            if (window.viewerActive) return String(viewerKey(event, viewer.item))
            return String(gridKey(event, window.activeGrid))
        }
        case "select": {
            // "select 1,2,5": these grid items (screenshots of Compare and the culling view of a selection).
            const grid = window.activeGrid
            if (!grid) return "no grid"
            const indices = rest.split(",").map(n => parseInt(n))
            grid.selectIndex(indices[0])
            for (let i = 1; i < indices.length; ++i)
                grid.selectIndex(indices[i], false, true)
            return String(grid.selectionCount)
        }
        case "ids": {
            const grid = window.activeGrid
            if (!grid || !grid.model) return "no grid"
            return JSON.stringify(rest.split(",").map(n => grid.model.fileIdAt(parseInt(n))))
        }
        case "mark": return JSON.stringify(cullActions.mark(parseInt(rest)))
        case "marks": {
            const grid = window.activeGrid
            if (!grid || !grid.model) return "no grid"
            const result = []
            for (let i = 0; i < Math.min(grid.model.count, parseInt(rest) || 12); ++i)
                result.push(cullActions.mark(grid.model.fileIdAt(i)).text || "-")
            return JSON.stringify(result)
        }
        case "undo": cullActions.undo(); return cullActions.undoText
        case "view": openCullingView(); return String(cullView.active)
        case "view-close": if (cullView.item) cullView.item.closeRequested(cullView.item.currentFileId); return "closed"
        case "view-do": return cullView.item ? cullView.item.automation(rest) : "no culling view"
        case "compare": {
            const ids = window.activeGrid ? window.activeGrid.selectedFileIds() : []
            openCompare(ids)
            return String(compareView.active)
        }
        case "compare-do": return compareView.item ? compareView.item.automation(rest) : "no compare"
        case "compare-close": compareView.active = false; return "closed"
        case "similar": showSimilar(parseInt(rest) || photoTarget()); return "opened"
        case "insights": window.navigate("insights"); return "opened"
        case "editors": return JSON.stringify(editorsModel.editors)
        case "edit-in": {
            // "edit-in <fileId> <editorId>" ("none": only download and watch).
            editIn(parseInt(parts[1]), parts[2] || "none")
            return "editing"
        }
        case "edit-sessions": return JSON.stringify(editorsModel.sessions)
        case "edit-path": return editorsModel.localPath(parseInt(rest))
        case "edit-done": editorsModel.done(parseInt(rest)); return "done"
        case "edit-copy": editorsModel.saveAsCopy = rest !== "off"; return String(editorsModel.saveAsCopy)
        case "auto-advance": cullActions.autoAdvance = rest !== "off"; return String(cullActions.autoAdvance)
        case "rejected": return JSON.stringify(cullActions.rejectedFiles())
        }
        return "unknown cull command"
    }

    CullActions {
        id: cullActions
        session: App.session
        onFeedback: text => hud.show(text)
    }
    CullEditorsModel {
        id: editorsModel
        session: App.session
        onMessage: text => window.showMessage(text)
    }
    MediaModel {
        id: selectionModel
        session: App.session
        source: "ids"
        keepOrder: true
    }

    // The culling view and Compare, over the window like the viewer.
    Loader {
        id: cullView
        property var model
        property int startIndex: 0
        property var sourceGrid: null
        anchors.fill: parent
        active: false
        focus: active
        sourceComponent: CullView {
            model: cullView.model
            currentIndex: cullView.startIndex
            onCloseRequested: fileId => cull.closeCullingView(fileId)
        }
    }
    Loader {
        id: compareView
        property var fileIds: []
        anchors.fill: parent
        active: false
        focus: active
        sourceComponent: CullCompare {
            fileIds: compareView.fileIds
            onCloseRequested: {
                compareView.active = false
                if (window.activeGrid)
                    window.activeGrid.forceActiveFocus()
            }
        }
    }

    CullHud { id: hud }

    // Photos open in other apps (Apple: the toolbar button's list), with their state and Done.
    Rectangle {
        id: editPanel
        visible: editorsModel.sessions.length > 0
        anchors.left: parent.left
        anchors.bottom: parent.bottom
        anchors.margins: 16
        width: Math.min(420, parent.width - 32)
        height: editColumn.implicitHeight + 20
        radius: Theme.radius + 4
        color: Theme.dark ? "#3a3a3c" : "#2c2c2e"
        ColumnLayout {
            id: editColumn
            anchors.fill: parent
            anchors.margins: 10
            spacing: 6
            Label {
                text: qsTr("Open in other apps")
                color: Qt.rgba(1, 1, 1, 0.7)
                font: Theme.smallFont
            }
            Repeater {
                model: editorsModel.sessions
                delegate: RowLayout {
                    required property var modelData
                    Layout.fillWidth: true
                    spacing: 8
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 0
                        Label {
                            textFormat: Text.PlainText
                            Layout.fillWidth: true
                            text: modelData.editor ? qsTr("%1 in %2").arg(modelData.name).arg(modelData.editor) : modelData.name
                            color: "white"
                            elide: Text.ElideMiddle
                        }
                        Label {
                            textFormat: Text.PlainText
                            Layout.fillWidth: true
                            text: modelData.state
                            color: Qt.rgba(1, 1, 1, 0.7)
                            font: Theme.smallFont
                            elide: Text.ElideRight
                        }
                    }
                    Button {
                        text: qsTr("Done")
                        onClicked: editorsModel.done(modelData.fileId)
                    }
                }
            }
        }
    }

    Dialog {
        id: deleteRejectedDialog
        property var fileIds: []
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: fileIds.length > 0 ? qsTr("Delete %n rejected photo(s)?", "", fileIds.length) : qsTr("No rejected photos")
        standardButtons: fileIds.length > 0 ? Dialog.Cancel | Dialog.Ok : Dialog.Ok
        Label {
            width: 380
            wrapMode: Text.Wrap
            text: deleteRejectedDialog.fileIds.length === 0
                  ? qsTr("Reject photos with X; they can then be deleted together. Picked photos are never deleted.")
                  : App.session && App.session.features.trashbin
                    ? qsTr("Deleted items go to the trash bin of your Nextcloud, where they can be restored.")
                    : qsTr("Your server has no trash bin; this can't be undone.")
        }
        onAccepted: {
            if (fileIds.length === 0)
                return
            App.session.deleteItems(fileIds)
            window.showMessage(qsTr("Deleted %n rejected photo(s).", "", fileIds.length))
        }
    }
}
