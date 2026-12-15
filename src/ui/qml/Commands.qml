// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma Singleton
import QtQuick
import Nextcloud.Photos

/// The app's commands for every QML file: `Commands.all.upload`, `Commands.all.settings.trigger()`. The actions
/// themselves are AppCommands.qml; the main window creates them (their shortcuts belong to it) and puts them here
/// while it is being built (AppWindowParts.qml), before any page asks.
QtObject {
    property AppCommands all
}
