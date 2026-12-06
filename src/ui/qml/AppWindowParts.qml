// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import Nextcloud.Photos

/// What the main window gives to the singletons the pages use (Commands, AppWindow, Notifier): Main.qml declares one
/// of these and names its parts. A part is handed on the moment it is set. `commands` must be written as an object
/// (`commands: AppCommands {}`): QML assigns objects while it builds the window, before it evaluates any binding, so
/// no page ever sees `Commands.all` empty.
QtObject {
    property AppCommands commands
    onCommandsChanged: Commands.all = commands

    property ApplicationWindow window
    onWindowChanged: AppWindow.window = window

    property Overlays overlays
    onOverlaysChanged: {
        AppWindow.overlays = overlays
        Notifier.mainBanner = overlays ? overlays.banner : null
    }
}
