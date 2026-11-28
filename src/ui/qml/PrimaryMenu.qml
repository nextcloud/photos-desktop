// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls

/// GNOME's primary menu (☰) and Windows' "More" (…) menu: what the menu bar holds on KDE and the Mac.
Menu {
    MenuItem { action: window.commands.newAlbum }
    MenuItem { action: window.commands.exportSelection }
    MenuSeparator {}
    // Editing (D5)
    MenuItem { action: window.commands.editPhoto }
    MenuItem { action: window.commands.rotateRight }
    MenuItem { action: window.commands.copyEdits }
    MenuItem { action: window.commands.pasteEdits }
    MenuSeparator {}
    MenuItem { action: window.commands.selectAll }
    MenuItem { action: window.commands.squareTiles }
    MenuItem { action: window.commands.toggleSidebar }
    MenuItem { action: window.commands.fullScreen }
    MenuSeparator {}
    MenuItem { action: window.commands.settings }
    MenuItem {
        text: qsTr("Keyboard Shortcuts")
        visible: Theme.isGnome
        height: visible ? implicitHeight : 0
        onTriggered: shortcutsDialog.open()
    }
    MenuItem { action: window.commands.about }
    MenuSeparator { visible: Theme.isWindows }
    MenuItem {
        action: window.commands.quit
        visible: Theme.isWindows || Theme.isGnome
        height: visible ? implicitHeight : 0
    }

    ShortcutsDialog { id: shortcutsDialog; parent: Overlay.overlay; anchors.centerIn: parent }
}
