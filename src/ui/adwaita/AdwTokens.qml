// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// linux-polish: libadwaita's colours and metrics (1.6) for the few controls of the GNOME look that differ from Fusion.

pragma Singleton

import QtQuick

QtObject {
    readonly property bool dark: Qt.styleHints.colorScheme === Qt.ColorScheme.Dark
    /// The app's accent (Nextcloud blue), as the palette has it.
    readonly property color accent: dark ? "#3aa8e8" : "#0082c9"
    readonly property color accentPressed: dark ? "#2b93d1" : "#0070ad"
    readonly property color foreground: dark ? "#ffffff" : "#000006"
    readonly property color popoverBackground: dark ? "#36363a" : "#ffffff"
    readonly property color dialogBackground: dark ? "#36363a" : "#ffffff"
    readonly property color shadow: Qt.rgba(0, 0, 0, dark ? 0.45 : 0.2)
    readonly property real radius: 6
    readonly property real popoverRadius: 12
    readonly property real dialogRadius: 14
    readonly property real controlHeight: 34

    /// alpha(currentColor, a) of the stylesheet.
    function fg(a) { return Qt.rgba(foreground.r, foreground.g, foreground.b, a) }
    function tint(color, a) { return Qt.rgba(color.r, color.g, color.b, a) }
}
