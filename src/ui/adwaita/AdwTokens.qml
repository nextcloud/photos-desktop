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
    /// The accent as a fill behind white text (suggested-action buttons): 5:1 against white in both schemes, as
    /// Theme.accentFill (white on `accent` is 4.2:1 in light and 2.6:1 in dark mode).
    readonly property color accentFill: dark ? "#1a73b8" : "#0071b0"
    readonly property color accentFillHovered: dark ? "#1b77bf" : "#0079bc"
    readonly property color accentPressed: dark ? "#16659f" : "#00639a"
    readonly property color foreground: dark ? "#ffffff" : "#000006"
    readonly property color popoverBackground: dark ? "#36363a" : "#ffffff"
    readonly property color dialogBackground: dark ? "#36363a" : "#ffffff"
    readonly property color shadow: Qt.rgba(0, 0, 0, dark ? 0.45 : 0.2)
    readonly property real radius: 6
    readonly property real popoverRadius: 12
    readonly property real dialogRadius: 14
    readonly property real controlHeight: 34

    /// Reduce Motion. The app sets it (Main.qml, from Motion.reduced: one source for the whole app); the style cannot
    /// ask the desktop itself.
    property bool reduceMotion: false
    /// A control's own transition (a switch's knob, a dialog that grows in): nothing with Reduce Motion.
    function moving(milliseconds) { return reduceMotion ? 0 : milliseconds }
    /// A fade: it stays with Reduce Motion (nothing moves).
    function fading(milliseconds) { return milliseconds }
    /// One run of the indeterminate progress bar. It keeps running with Reduce Motion (it says "still working"), slower.
    readonly property int busy: reduceMotion ? 1800 : 900

    /// alpha(currentColor, a) of the stylesheet.
    function fg(a) { return Qt.rgba(foreground.r, foreground.g, foreground.b, a) }
    function tint(color, a) { return Qt.rgba(color.r, color.g, color.b, a) }
}
