// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// What the commands act on (AppWindow.selection): the selection of the grid in front, and the photos that the edit,
/// collage, postcard and sticker commands take — the editor's photo, the viewer's, or the selected ones.
QtObject {
    id: selection

    /// The grid of the page in front.
    property PhotoGrid grid
    property bool viewerActive: false
    /// The open viewer (Viewer.qml), or null.
    property var viewer
    property bool editorActive: false
    property var editorFileId: 0

    readonly property int count: grid ? grid.selectionCount : 0
    readonly property bool allFavorite: {
        void selection.modelRevision // linux-polish: re-evaluated when the items change (a second toggle did nothing before)
        if (!grid || count === 0 || !grid.model)
            return false
        const indices = grid.selectedIndices()
        for (let i = 0; i < indices.length; ++i) {
            if (!grid.model.get(indices[i]).isFavorite)
                return false
        }
        return true
    }
    property int modelRevision: 0
    readonly property Connections modelWatch: Connections {
        target: selection.grid ? selection.grid.model : null
        ignoreUnknownSignals: true
        function onDataChanged() { selection.modelRevision++ }
        function onModelReset() { selection.modelRevision++ }
        function onLayoutChanged() { selection.modelRevision++ }
    }

    /// The photos (no videos) a command acts on: the viewer's photo, else the selected photos of the grid.
    readonly property var photoTargets: {
        if (!App.session)
            return []
        if (viewerActive && viewer)
            return viewer.currentFileId && !viewer.isVideo ? [viewer.currentFileId] : []
        if (!grid || count === 0 || !grid.model)
            return []
        const result = []
        const indices = grid.selectedIndices()
        for (let i = 0; i < indices.length; ++i) {
            const entry = grid.model.get(indices[i])
            if (!entry.isVideo)
                result.push(entry.fileId)
        }
        return result
    }
    /// Editing (D5): the photos the edit commands act on (the editor's photo first).
    readonly property int editsRevision: App.session && App.session.edits ? App.session.edits.revision : -1
    readonly property var editTargets: !App.session || !App.session.edits ? [] : editorActive ? [editorFileId] : photoTargets
}
