// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls

/// A ToolButton with one of the app's icons: `iconId` is a name of Theme's icon table ("upload", "trash", …). The icon is
/// the desktop's theme icon on Linux, the Fluent glyph on Windows and the bundled SVG otherwise (Theme.iconName,
/// Theme.iconSource).
ToolButton {
    property string iconId
    icon.name: Theme.iconName(iconId)
    icon.source: Theme.iconSource(iconId)
}
