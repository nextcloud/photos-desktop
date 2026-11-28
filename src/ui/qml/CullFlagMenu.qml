// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import Nextcloud.Photos.Core

/// Flag ▸ (Apple §15.2): Pick (P), Reject (X), Unflag (U).
Menu {
    id: menu
    property var targets: function() { return [] }
    title: qsTr("Flag")
    enabled: !!window.cull && !!App.session
    MenuItem {
        text: qsTr("Pick")
        icon.name: Theme.iconName("pick")
        icon.source: Theme.iconSource("pick")
        onTriggered: window.cull.flag(menu.targets(), "pick")
    }
    MenuItem {
        text: qsTr("Reject")
        icon.name: Theme.iconName("reject")
        icon.source: Theme.iconSource("reject")
        onTriggered: window.cull.flag(menu.targets(), "reject")
    }
    MenuItem { text: qsTr("Unflag"); onTriggered: window.cull.flag(menu.targets(), "none") }
}
