// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import Nextcloud.Photos

/// What the main window gives to the singletons the pages use (Commands, AppWindow, Notifier, AutomationRegistry): Main.qml declares one
/// of these and names its parts. A part is handed on the moment it is set. `commands` must be written as an object
/// (`commands: AppCommands {}`): QML assigns objects while it builds the window, before it evaluates any binding, so
/// no page ever sees `Commands.all` empty.
QtObject {
    property AppCommands commands
    onCommandsChanged: Commands.all = commands

    property ApplicationWindow mainWindow
    onMainWindowChanged: AppWindow.window = mainWindow

    /// Automation is allowed (main.cpp: debug builds or NCP_AUTOMATION=1).
    property bool automationEnabled: false
    onAutomationEnabledChanged: AutomationRegistry.enabled = automationEnabled

    /// The window's content: the pages and what lies over them.
    property Overlays content
    onContentChanged: {
        AppWindow.overlays = content
        Notifier.mainBanner = content ? content.banner : null
    }
}
