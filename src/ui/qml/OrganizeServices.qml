// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// The window-wide parts of the organising tools (SPEC-2026-11-27 §7.1 rows §15.7, §16.4): Import Library…, the smart album
/// builder, Rename…, Set Location from Photo…, Geotag from GPS Track…, and the folder rules that run after each sync.
/// One instance in the main window.
Item {
    id: services

    readonly property alias folderRules: folderRuleModel
    readonly property bool importOpen: importLoader.active

    function openImport() {
        if (importLoader.active && importLoader.item) {
            importLoader.item.show()
            importLoader.item.raise()
            importLoader.item.requestActivate()
        } else {
            importLoader.active = true
        }
    }
    function newSmartAlbum() { builderDialog.openNew() }
    function editSmartAlbum(id) { builderDialog.openAlbum(id) }
    function rename(fileIds) { if (fileIds.length > 0) renameDialog.openFor(fileIds) }
    function placeFromPhoto(fileIds) { if (fileIds.length > 0) placeDialog.openFor(fileIds) }
    function geotag(fileIds) { gpxDialog.openFor(fileIds || []) }

    /// Automation (smoke tests and screenshots): its commands by name (AutomationRegistry). The import window is grabbed with
    /// `screenshot-window Import Library|<path>`.
    Component.onCompleted: AutomationRegistry.registerOther(
        (name, argument) => services.automation(name, argument, AppWindow.activeGrid ? AppWindow.activeGrid.selectedFileIds() : []))
    function automation(command, argument, fileIds) {
        switch (command) {
        case "library-import":
            openImport()
            if (argument.length > 0)
                Qt.callLater(() => importLoader.item.importer.addSources(argument.split("|")))
            return "opened"
        case "library-import-start": importLoader.item.importer.start(); return "started"
        case "library-import-pause": importLoader.item.importer.pause(); return "pausing"
        case "library-import-resume": importLoader.item.importer.resume(); return "resuming"
        case "library-import-destination": importLoader.item.importer.destination = argument; return importLoader.item.importer.destination
        case "library-import-state": {
            if (!importLoader.item)
                return "closed"
            const m = importLoader.item.importer
            return JSON.stringify({ phase: m.phase, error: m.error, plan: m.plan, progress: m.progress, result: m.result,
                                    unfinished: m.unfinished })
        }
        case "library-import-close": if (importLoader.item) importLoader.item.close(); return "closing"
        case "smart-new":
            builderDialog.openNew()
            if (argument.length > 0) builderDialog.builder.name = argument
            return "opened"
        case "smart-edit": builderDialog.openAlbum(argument); return builderDialog.builder.albumId
        case "smart-add": {
            // "<type> [value]"
            const parts = argument.split(" ")
            builderDialog.builder.addCondition(parts[0])
            if (parts.length > 1)
                builderDialog.builder.setConditionField(builderDialog.builder.conditions.length - 1, "value", parts.slice(1).join(" "))
            return JSON.stringify(builderDialog.builder.conditions.map(c => c.label))
        }
        case "smart-set": {
            // "<index> <field> <value>"
            const parts = argument.split(" ")
            const value = parts.slice(2).join(" ")
            builderDialog.builder.setConditionField(parseInt(parts[0]), parts[1], value === "true" ? true : value === "false" ? false : value)
            return JSON.stringify(builderDialog.builder.conditions.map(c => c.label))
        }
        case "smart-match": builderDialog.builder.match = argument; return builderDialog.builder.match
        case "smart-state":
            return JSON.stringify({ name: builderDialog.builder.name, count: builderDialog.builder.count, counting: builderDialog.builder.counting,
                                    rule: builderDialog.builder.ruleJson(), canSave: builderDialog.builder.canSave })
        case "smart-save": builderDialog.accept(); return "saved"
        case "rename": {
            renameDialog.openFor(fileIds)
            if (argument.length > 0) { renameDialog.setPattern(argument) }
            return JSON.stringify(renameDialog.preview.map(p => p.newName))
        }
        case "rename-ok": renameDialog.accept(); return "renamed"
        case "rename-undo": batchFixes.undoRename(); return "undone"
        case "place": placeDialog.openFor(fileIds); return String(placeDialog.candidates.length)
        case "place-pick": placeDialog.picked = parseInt(argument) || 0; return placeDialog.pickedPhoto ? placeDialog.pickedPhoto.name : "none"
        case "place-ok": { const n = placeDialog.apply(); placeDialog.close(); return String(n) }
        case "gpx": gpxDialog.openFor(fileIds); if (argument.length > 0) gpxDialog.model.load(argument.split("|")); return "opened"
        case "gpx-offset": gpxDialog.model.offsetMinutes = parseInt(argument) || 0; return String(gpxDialog.model.matches.length)
        case "gpx-only": gpxDialog.model.onlyWithoutLocation = argument !== "false"; return String(gpxDialog.model.candidateCount)
        case "gpx-suggest": return gpxDialog.model.suggestOffset() ? String(gpxDialog.model.offsetMinutes) : "none"
        case "gpx-state":
            return JSON.stringify({ points: gpxDialog.model.pointCount, matches: gpxDialog.model.matches.length,
                                    candidates: gpxDialog.model.candidateCount, offset: gpxDialog.model.offsetMinutes,
                                    error: gpxDialog.model.error })
        case "gpx-ok": gpxDialog.accept(); return "applied"
        case "gpx-undo": gpxDialog.model.undo(); return "undone"
        case "close-dialogs":
            builderDialog.close(); renameDialog.close(); placeDialog.close(); gpxDialog.close()
            return "closed"
        case "folder-rules-run": folderRuleModel.runNow(); return "running"
        case "folder-rule-add": {
            // JSON of a rule.
            return folderRuleModel.saveRule(JSON.parse(argument))
        }
        case "folder-rules-state": return JSON.stringify({ rules: folderRuleModel.rules, log: folderRuleModel.log, running: folderRuleModel.running })
        }
        return "unknown"
    }

    BatchFixes {
        id: batchFixes
        session: App.session
        onChanged: message => Notifier.showMessage(message, batchFixes.canUndoRename ? qsTr("Undo") : "",
                                                   batchFixes.canUndoRename ? () => batchFixes.undoRename() : null)
    }
    MetadataEditor {
        id: placeEditor
        session: App.session
        onChanged: message => Notifier.showMessage(message, placeEditor.canUndo ? qsTr("Undo") : "",
                                                   placeEditor.canUndo ? () => placeEditor.undo() : null)
    }
    // Runs the rules after each sync on this device.
    FolderRuleModel {
        id: folderRuleModel
        session: App.session
        onMessage: text => Notifier.showMessage(text)
    }

    SmartAlbumBuilderDialog {
        id: builderDialog
        onSaved: (albumId, name) => {
            Notifier.showMessage(qsTr("Saved “%1”.").arg(name))
            Navigator.navigate("smartAlbum", { smartAlbumId: albumId })
        }
    }
    BatchRenameDialog {
        id: renameDialog
        fixes: batchFixes
    }
    BatchPlaceDialog {
        id: placeDialog
        fixes: batchFixes
        editor: placeEditor
    }
    GpxGeotagDialog {
        id: gpxDialog
        onChangedMessage: (message, canUndo) => Notifier.showMessage(message, canUndo ? qsTr("Undo") : "",
                                                                     canUndo ? () => gpxDialog.model.undo() : null)
    }

    Loader {
        id: importLoader
        active: false
        sourceComponent: LibraryImportWindow {
            transientParent: null
            onClosing: if (importer.phase !== "running") importLoader.active = false
        }
        onLoaded: {
            item.show()
            item.requestActivate()
        }
    }
}
