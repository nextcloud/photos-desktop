// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls

/// The menu bar of the Mac (native, in the screen's menu bar) and of KDE Plasma (in the window, with a Settings menu
/// as KDE apps have). Windows 11 and GNOME apps have none; their commands are in toolbars and menus.
MenuBar {
    id: bar
    required property var commands

    Menu {
        title: qsTr("&File")
        MenuItem { action: bar.commands.newAlbum }
        // Manual upload (feat/qt-upload)
        MenuItem { action: bar.commands.upload }
        MenuItem { action: bar.commands.uploadFolder }
        MenuItem { action: bar.commands.openPublicLink }
        MenuSeparator {}
        MenuItem { action: bar.commands.exportSelection }
        MenuItem { action: bar.commands.importFromDevice } // D3
        MenuItem { action: bar.commands.importLibrary } // organize
        MenuItem { action: bar.commands.newSmartAlbum } // organize
        MenuSeparator { visible: !Theme.isMac }
        MenuItem { action: bar.commands.quit; visible: !Theme.isMac; height: visible ? implicitHeight : 0 }
    }
    Menu {
        title: qsTr("&Edit")
        MenuItem { action: bar.commands.selectAll }
        MenuItem { action: bar.commands.deselectAll }
        MenuSeparator {}
        MenuItem { action: bar.commands.favorite }
        MenuItem { action: bar.commands.remove }
        MenuSeparator {}
        MenuItem { action: bar.commands.info }
        MenuItem { action: bar.commands.search }
    }
    // Editing (D5)
    Menu {
        title: qsTr("&Image")
        MenuItem { action: bar.commands.editPhoto }
        MenuSeparator {}
        MenuItem { action: bar.commands.rotateRight }
        MenuItem { action: bar.commands.rotateLeft }
        MenuSeparator {}
        MenuItem { action: bar.commands.copyEdits }
        MenuItem { action: bar.commands.pasteEdits }
        MenuSeparator {}
        MenuItem { action: bar.commands.revertEdits }
        // organize: batch fixes, GPX geotagging
        MenuSeparator {}
        MenuItem { action: bar.commands.renameSelection }
        MenuItem { action: bar.commands.locationFromPhoto }
        MenuItem { action: bar.commands.geotagFromTrack }
    }
    Menu {
        title: qsTr("&View")
        MenuItem { action: bar.commands.zoomIn }
        MenuItem { action: bar.commands.zoomOut }
        MenuItem { action: bar.commands.squareTiles }
        MenuSeparator {}
        MenuItem { action: bar.commands.toggleSidebar }
        MenuItem { action: bar.commands.fullScreen }
        MenuSeparator {}
        MenuItem { action: bar.commands.syncNow }
    }
    Menu {
        title: qsTr("&Go")
        MenuItem { action: bar.commands.goLibrary }
        MenuItem { action: bar.commands.goPhotos }
        MenuItem { action: bar.commands.goVideos }
        MenuItem { action: bar.commands.goFavorites }
        MenuItem { action: bar.commands.goPlaces }
        MenuItem { action: bar.commands.goAlbums }
        MenuItem { action: bar.commands.goShared }
        // Discover
        MenuItem { action: bar.commands.goMemories }
        MenuSeparator {}
        MenuItem { action: bar.commands.commandPalette }
    }
    Menu {
        title: qsTr("&Settings")
        // On the Mac, Settings… moves into the application menu by itself.
        MenuItem { action: bar.commands.settings }
        MenuItem { action: bar.commands.lockNow } // Discover: app lock
    }
    Menu {
        title: qsTr("&Help")
        MenuItem {
            text: qsTr("Nextcloud Photos Help")
            onTriggered: Qt.openUrlExternally("https://docs.nextcloud.com/")
        }
        MenuItem { action: bar.commands.about }
    }
}
