// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls

/// GNOME's primary menu (☰) and Windows' "More" (…) menu: what the menu bar holds on KDE and the Mac.
Menu {
    MenuItem { action: window.commands.newAlbum }
    // Manual upload (feat/qt-upload)
    MenuItem { action: window.commands.upload }
    MenuItem { action: window.commands.uploadFolder }
    MenuItem { action: window.commands.exportSelection }
    MenuItem { action: window.commands.createCollage } // delight-b
    MenuItem { action: window.commands.importFromDevice; visible: enabled; height: visible ? implicitHeight : 0 } // D3
    MenuItem { action: window.commands.openPublicLink }
    MenuItem { action: window.commands.addFromPhone } // delight-a
    MenuItem { action: window.commands.importLibrary } // organize
    MenuItem { action: window.commands.newSmartAlbum } // organize
    MenuItem { action: window.commands.geotagFromTrack } // organize
    MenuSeparator {}
    // Editing (D5)
    MenuItem { action: window.commands.editPhoto }
    MenuItem { action: window.commands.rotateRight }
    MenuItem { action: window.commands.copyEdits }
    MenuItem { action: window.commands.pasteEdits }
    MenuItem { action: window.commands.applyPreset } // edit2
    MenuItem { action: window.commands.commandPalette } // Discover
    // photographer: culling view, Insights (Apple §15.2, §16.5)
    MenuItem { action: window.commands.cullingView }
    MenuItem { action: window.commands.goInsights }
    MenuSeparator {}
    MenuItem { action: window.commands.syncNow }
    MenuItem { action: window.commands.selectAll }
    MenuItem { action: window.commands.squareTiles }
    MenuItem { action: window.commands.toggleSidebar }
    MenuItem { action: window.commands.fullScreen }
    // delight-a: photo frame and Guest Mode
    MenuItem { action: window.commands.photoFrame }
    MenuItem { action: window.commands.guestMode }
    MenuSeparator {}
    MenuItem { action: window.commands.settings }
    MenuItem { action: window.commands.lockNow; visible: AppLock.enabled; height: visible ? implicitHeight : 0 } // Discover
    MenuItem {
        text: qsTr("Keyboard Shortcuts")
        visible: Theme.isGnome
        height: visible ? implicitHeight : 0
        onTriggered: shortcutsDialog.open()
    }
    MenuItem { action: window.commands.about }
    // linux-polish: KDE shows this menu while its menu bar is hidden; the way back.
    MenuItem { action: window.commands.toggleMenuBar; visible: Theme.isKde; height: visible ? implicitHeight : 0 }
    MenuSeparator { visible: Theme.isWindows || Theme.isKde }
    MenuItem {
        action: window.commands.quit
        visible: Theme.isWindows || Theme.isGnome || Theme.isKde
        height: visible ? implicitHeight : 0
    }

    ShortcutsDialog { id: shortcutsDialog; parent: Overlay.overlay; anchors.centerIn: parent }
}
