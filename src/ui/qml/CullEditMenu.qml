// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import Nextcloud.Photos.Core

/// Edit in ▸ (SPEC-2026-11-27 §7.1 row §15.2): the photo editors installed on this computer and the default app. The saved result
/// goes back to the Nextcloud as a new version, or as a copy when chosen.
Menu {
    id: menu
    /// Returns the photo to edit (a file id, 0 for none).
    property var target: function() { return 0 }
    title: Theme.isMac ? qsTr("Edit With") : qsTr("Edit in")
    enabled: !!window.cull && !!App.session
    Repeater {
        model: menu.opened && window.cull ? window.cull.editors.editors : []
        delegate: MenuItem {
            required property var modelData
            text: modelData.name
            onTriggered: window.cull.editIn(menu.target(), modelData.id)
        }
    }
    MenuSeparator {}
    MenuItem {
        text: qsTr("Save Edits as a Copy")
        checkable: true
        checked: !!window.cull && window.cull.editors.saveAsCopy
        onTriggered: window.cull.editors.saveAsCopy = checked
    }
}
