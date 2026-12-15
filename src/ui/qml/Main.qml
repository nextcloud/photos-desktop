// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import Nextcloud.Photos
import Nextcloud.Photos.Adwaita as Adwaita
import Nextcloud.Photos.Core

/// The main window. Its content is Overlays.qml (the pages and what lies over them), its commands AppCommands.qml;
/// other QML files reach both through the singletons Commands, AppWindow, Navigator and Notifier, never through this
/// file.
ApplicationWindow {
    id: window
    // Right-to-left languages: the whole window mirrors (SPEC §9.2); Icon mirrors the arrows that say a direction.
    LayoutMirroring.enabled: Application.layoutDirection === Qt.RightToLeft
    LayoutMirroring.childrenInherit: true

    width: 1280
    height: 820
    minimumWidth: 720
    minimumHeight: 480
    /// Set by main.cpp: started with --minimized (in the tray); automation commands are allowed.
    property bool startMinimized: false
    property bool automationEnabled: false
    visible: !startMinimized && !GuestMode.active // delight-a: Guest Mode shows its own window
    // Locked: nothing of the account in the title (task switchers and the taskbar show it).
    title: !AppLock.locked && overlays.viewerActive && overlays.viewerItem
           ? overlays.viewerItem.title + " – " + qsTr("Nextcloud Photos") : qsTr("Nextcloud Photos")
    color: windowChrome.radius > 0 ? "transparent" : Theme.contentBackground
    // linux-polish: GNOME draws its title bar in the app (client-side decorations, SPEC §6.3): the page headers are
    // the header bar; CsdWindowChrome resizes and rounds the frameless window.
    flags: Csd.enabled ? (Qt.Window | Qt.FramelessWindowHint) : Qt.Window
    CsdWindowChrome { id: windowChrome }
    // The GNOME look's own controls (src/ui/adwaita) get Reduce Motion from the app's one source.
    Binding { target: Adwaita.AdwTokens; property: "reduceMotion"; value: Motion.reduced }
    CsdTitleBar {
        anchors.left: parent.left
        anchors.right: parent.right
        z: 1000
        visible: active && !App.session // sign-in; the lock screen has its own
    }

    // The commands, shared by menus, toolbars and shortcuts (SPEC §6.7), and the window's parts for the singletons.
    AppWindowParts {
        commands: AppCommands { id: commandSet }
        mainWindow: window
        automationEnabled: window.automationEnabled
        content: overlays
    }

    menuBar: AppWindow.menuBarShown ? menuBarItem : null
    AppMenuBar {
        id: menuBarItem
        commands: commandSet
        visible: AppWindow.menuBarShown
    }

    Overlays {
        id: overlays
        anchors.fill: parent
    }
    onClosing: close => { if (GuestMode.active) close.accepted = false }

    // MARK: Called by main.cpp

    /// Files or links handed over by a second launch or the command line.
    function openArguments(args) { overlays.openArguments(args) }
    /// Settings at a page by name ("about" for the self-test).
    function openSettingsPage(name) { overlays.openSettingsPage(name) }
    function showGuestWindow() { overlays.showGuestWindow() }

    /// One automation command (screenshots and UI smoke tests; debug builds or NCP_AUTOMATION=1). The commands are in
    /// Automation.qml and in the parts they drive; they are loaded only when automation is on.
    function automation(name, argument) { return AutomationRegistry.run(name, argument) }
    Loader {
        active: window.automationEnabled
        sourceComponent: Automation { mainWindow: window }
    }

    Component.onCompleted: PerfProbe.attach(window)
}
