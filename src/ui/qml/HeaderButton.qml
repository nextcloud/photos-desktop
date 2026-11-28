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
    ToolTip.visible: hovered && display === AbstractButton.IconOnly && text.length > 0
    ToolTip.delay: 600
    ToolTip.text: text
}
