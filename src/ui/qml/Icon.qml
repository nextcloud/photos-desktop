// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls.impl

/// A tinted icon by semantic name, from the platform's own icon set (see Theme.icons).
IconImage {
    id: icon
    property string iconId
    property real size: 18

    name: Theme.iconName(iconId)
    source: Theme.iconSource(iconId)
    sourceSize: Qt.size(size, size)
    width: size
    height: size
    color: Theme.text
    fillMode: Image.PreserveAspectFit
}
