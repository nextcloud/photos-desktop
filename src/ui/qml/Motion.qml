// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// d8-quality: motion tokens per platform (SPEC §6.3, Apple §17). Durations and curves follow each desktop's own motion:
// Fluent (Windows 11: 167/250/333 ms, "fast out, slow in" decelerate), libadwaita (GNOME: 200–250 ms ease-out-cubic),
// Kirigami/Breeze (KDE: Units.shortDuration 100, longDuration 200 ms, in-out-quad) and AppKit (macOS: 0.2–0.3 s).
//
// One source of truth for Reduce Motion: AmbientLook.reduceMotion (platform::AmbientDesktop::reduceMotion(), which also
// serves films and Then and Now). With it, movement and scaling stop (`moves` is false, `fast`/`normal`/`slow` are 0)
// and only cross-fades remain (`fade`), as in the Apple app (§17: "fades instead of movement").

pragma Singleton

import QtQuick
import Nextcloud.Photos

QtObject {
    readonly property bool reduced: AmbientLook.reduceMotion
    /// Whether things may move, grow or shrink.
    readonly property bool moves: !reduced

    readonly property int fast: reduced ? 0 : Theme.isWindows ? 167 : Theme.isKde ? 100 : Theme.isGnome ? 200 : 160
    readonly property int normal: reduced ? 0 : Theme.isWindows ? 250 : Theme.isKde ? 200 : Theme.isGnome ? 250 : 240
    readonly property int slow: reduced ? 0 : Theme.isWindows ? 333 : Theme.isKde ? 250 : Theme.isGnome ? 300 : 320
    /// Cross-fades stay with Reduce Motion (they do not move anything), a little shorter.
    readonly property int fade: reduced ? 150 : normal

    /// A duration of its own for something that moves or grows (a flight over the globe, a card that turns, a number
    /// that counts up): nothing with Reduce Motion.
    function moving(milliseconds) { return reduced ? 0 : milliseconds }
    /// A cross-fade longer than `fade` (living covers, the photo frame): it stays with Reduce Motion, short.
    function fading(milliseconds) { return reduced ? Math.min(150, milliseconds) : milliseconds }
    /// One turn of a busy indicator. It keeps turning with Reduce Motion: it is how the app says "still working".
    readonly property int spin: 1400

    /// Entering things decelerate; Fluent's decelerate curve is close to OutQuint, libadwaita uses ease-out-cubic.
    readonly property int enterEasing: Theme.isWindows ? Easing.OutQuint : Theme.isKde ? Easing.InOutQuad : Easing.OutCubic
    readonly property int exitEasing: Theme.isWindows ? Easing.InCubic : Theme.isKde ? Easing.InOutQuad : Easing.InCubic
    /// Hover lift of cards and tiles (Apple §17.7 "tiles lift under the pointer"): a small scale, never with Reduce Motion.
    readonly property real hoverScale: reduced ? 1.0 : Theme.isWindows ? 1.02 : Theme.isGnome ? 1.015 : 1.025
    /// How far a page moves in when it is pushed (Fluent "entrance" 40 px, GNOME's sliding 1/8 of the width is too much
    /// for a content pane, so a short slide everywhere).
    readonly property real pushDistance: reduced ? 0 : Theme.isWindows ? 40 : 24
}
