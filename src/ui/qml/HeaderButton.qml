// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls

/// A toolbar button: text beside the icon for primary commands on Windows and KDE (as their command bars and
/// toolbars do), icon-only with a tooltip on GNOME and the Mac.
ToolButton {
    id: button
    property string iconId
    property bool primary: false

    icon.name: Theme.iconName(iconId)
    icon.source: Theme.iconSource(iconId)
    icon.width: 18
    icon.height: 18
    display: primary && (Theme.isWindows || Theme.isKde) ? AbstractButton.TextBesideIcon : AbstractButton.IconOnly
    focusPolicy: Qt.TabFocus
    // d8-quality: KDE's theme icons (icon.name) are not drawn dimmed when the button is disabled (Undo/Redo in the
    // editor looked active); dim the button as Breeze does (its disabled opacity).
    opacity: Theme.isKde && !enabled ? 0.45 : 1
    /// The command's keyboard shortcut (a key sequence or a StandardKey), named in the tooltip.
    property var shortcut
    readonly property string shortcutText: shortcut !== undefined ? keyName.nativeText : ""
    Shortcut { id: keyName; sequence: button.shortcut !== undefined ? button.shortcut : ""; enabled: false }
    // The tooltip names icon-only buttons, and tells the shortcut of any button.
    ToolTip.visible: hovered && text.length > 0 && (display === AbstractButton.IconOnly || shortcutText.length > 0)
    ToolTip.delay: 600
    ToolTip.text: shortcutText.length > 0 ? qsTr("%1 (%2)").arg(text).arg(shortcutText) : text
}
