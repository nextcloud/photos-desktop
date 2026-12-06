// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls

/// GNOME's primary menu (☰) and Windows' "More" (…) menu: what the menu bar holds on KDE and the Mac.
Menu {
    MenuItem { action: Commands.all.newAlbum }
    // Manual upload (feat/qt-upload)
    MenuItem { action: Commands.all.upload }
    MenuItem { action: Commands.all.uploadFolder }
    MenuItem { action: Commands.all.exportSelection }
    MenuItem { action: Commands.all.createCollage } // delight-b
    MenuItem { action: Commands.all.importFromDevice; visible: enabled; height: visible ? implicitHeight : 0 } // D3
    MenuItem { action: Commands.all.openPublicLink }
    MenuItem { action: Commands.all.addFromPhone } // delight-a
    MenuItem { action: Commands.all.importLibrary } // organize
    MenuItem { action: Commands.all.newSmartAlbum } // organize
    MenuItem { action: Commands.all.geotagFromTrack } // organize
    MenuSeparator {}
    // Editing (D5)
    MenuItem { action: Commands.all.editPhoto }
    MenuItem { action: Commands.all.rotateRight }
    MenuItem { action: Commands.all.copyEdits }
    MenuItem { action: Commands.all.pasteEdits }
    MenuItem { action: Commands.all.applyPreset } // edit2
    MenuItem { action: Commands.all.commandPalette } // Discover
    // photographer: culling view, Insights (Apple §15.2, §16.5)
    MenuItem { action: Commands.all.cullingView }
    MenuItem { action: Commands.all.goInsights }
    MenuSeparator {}
    MenuItem { action: Commands.all.syncNow }
    MenuItem { action: Commands.all.selectAll }
    MenuItem { action: Commands.all.squareTiles }
    MenuItem { action: Commands.all.toggleSidebar }
    MenuItem { action: Commands.all.fullScreen }
    // delight-a: photo frame and Guest Mode
    MenuItem { action: Commands.all.photoFrame }
    MenuItem { action: Commands.all.guestMode }
    MenuSeparator {}
    MenuItem { action: Commands.all.settings }
    MenuItem { action: Commands.all.lockNow; visible: AppLock.enabled; height: visible ? implicitHeight : 0 } // Discover
    MenuItem {
        text: qsTr("Keyboard Shortcuts")
        visible: Theme.isGnome
        height: visible ? implicitHeight : 0
        onTriggered: shortcutsDialog.open()
    }
    MenuItem { action: Commands.all.about }
    // linux-polish: KDE shows this menu while its menu bar is hidden; the way back.
    MenuItem { action: Commands.all.toggleMenuBar; visible: Theme.isKde; height: visible ? implicitHeight : 0 }
    MenuSeparator { visible: Theme.isWindows || Theme.isKde }
    MenuItem {
        action: Commands.all.quit
        visible: Theme.isWindows || Theme.isGnome || Theme.isKde
        height: visible ? implicitHeight : 0
    }

    ShortcutsDialog { id: shortcutsDialog; parent: Overlay.overlay; anchors.centerIn: parent }
}
