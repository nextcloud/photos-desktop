// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

/// A toolbar button. On Windows and KDE (command bars, toolbars with text beside the icons) the buttons of a page
/// header are all labelled while the header has the room, and all icon-only when it has not (PageHeader decides for
/// the row); elsewhere the primary commands are labelled. GNOME and the Mac: icon-only. An icon-only button is named
/// by its tooltip (on hover and on keyboard focus) and to screen readers by its text.
IconToolButton {
    id: button
    property bool primary: false

    icon.width: 18
    icon.height: 18
    /// Whether the row this button is in (a page header's) labels its buttons; not in such a row: the primary ones.
    readonly property bool labelled: (Theme.isWindows || Theme.isKde) && text.length > 0
                                     && (parent && parent.showLabels !== undefined ? parent.showLabels : primary)
    /// The room the button takes with its label (PageHeader adds these up to see whether labels fit): the implicit
    /// width of a button like this one that shows its label, in the style that draws it (an estimate from the text's
    /// width was up to 10 px short per button on KDE, so a header that was full kept its labels).
    readonly property real labelWidth: labelProbe.item ? Math.ceil(labelProbe.item.implicitWidth) : 0
    Loader {
        id: labelProbe
        active: (Theme.isWindows || Theme.isKde) && button.text.length > 0
        sourceComponent: IconToolButton {
            visible: false
            text: button.text
            iconId: button.iconId
            font: button.font
            icon.width: button.icon.width
            icon.height: button.icon.height
            display: AbstractButton.TextBesideIcon
        }
    }
    display: labelled ? AbstractButton.TextBesideIcon : AbstractButton.IconOnly
    Accessible.name: text
    focusPolicy: Qt.TabFocus
    // d8-quality: KDE's theme icons (icon.name) are not drawn dimmed when the button is disabled (Undo/Redo in the
    // editor looked active); dim the button as Breeze does (its disabled opacity).
    opacity: Theme.isKde && !enabled ? 0.45 : 1
    /// The command's keyboard shortcut (a key sequence or a StandardKey), named in the tooltip.
    property var shortcut
    readonly property string shortcutText: shortcut !== undefined ? keyName.nativeText : ""
    Shortcut { id: keyName; sequence: button.shortcut !== undefined ? button.shortcut : ""; enabled: false }
    // The tooltip names icon-only buttons, and tells the shortcut of any button.
    ToolTip.visible: (hovered || visualFocus) && text.length > 0 && (display === AbstractButton.IconOnly || shortcutText.length > 0)
    ToolTip.delay: 600
    ToolTip.text: shortcutText.length > 0 ? qsTr("%1 (%2)").arg(text).arg(shortcutText) : text
}
