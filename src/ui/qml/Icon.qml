// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls.impl

/// A tinted icon by semantic name, from the platform's own icon set (see Theme.icons).
IconImage {
    id: icon
    property string iconId
    property real size: 18
    /// Right-to-left (LayoutMirroring at the window): arrows that say a direction point the other way. Off for an
    /// arrow that is turned to point up or down.
    property bool mirrorInRtl: iconId === "back" || iconId === "forward"

    name: Theme.iconName(iconId)
    source: Theme.iconSource(iconId)
    sourceSize: Qt.size(size, size)
    width: size
    height: size
    color: Theme.text
    fillMode: Image.PreserveAspectFit
    mirror: mirrorInRtl && icon.LayoutMirroring.enabled
}
