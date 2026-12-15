// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.impl

/// A ToolButton with one of the app's icons: `iconId` is a name of Theme's icon table ("upload", "trash", …). The icon is
/// the desktop's theme icon on Linux, the Fluent glyph on Windows and the bundled SVG otherwise (Theme.iconName,
/// Theme.iconSource).
ToolButton {
    id: button
    property string iconId
    icon.name: Theme.iconName(iconId)
    icon.source: Theme.iconSource(iconId)
    // The KDE look without KDE's own style (Fusion: outside Plasma, and where qqc2-desktop-style is not installed):
    // Fusion draws an icon as it is, and the bundled icons and Breeze's are dark, which is dark on dark in the dark
    // scheme. There the icon takes the label's colour. (KDE's style colours its icons itself; the other looks' styles
    // set icon.color.)
    Binding {
        when: Theme.isKde && button.contentItem instanceof IconLabel
        button.icon.color: button.palette.buttonText
    }
}
