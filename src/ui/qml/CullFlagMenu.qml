// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import Nextcloud.Photos.Core

/// Flag ▸ (Apple §15.2): Pick (P), Reject (X), Unflag (U).
Menu {
    id: flagMenu
    property var targets: function() { return [] }
    //: Menu title, noun: a photo's mark while sorting (pick or reject)
    title: qsTr("Flag")
    enabled: !!AppWindow.cull && !!App.session
    MenuItem {
        //: Verb, culling photos: mark this photo as one to keep
        text: qsTr("Pick")
        icon.name: Theme.iconName("pick")
        icon.source: Theme.iconSource("pick")
        onTriggered: AppWindow.cull.flag(flagMenu.targets(), "pick")
    }
    MenuItem {
        //: Verb, culling photos: mark this photo as one to throw out
        text: qsTr("Reject")
        icon.name: Theme.iconName("reject")
        icon.source: Theme.iconSource("reject")
        onTriggered: AppWindow.cull.flag(flagMenu.targets(), "reject")
    }
    MenuItem { text: qsTr("Unflag"); onTriggered: AppWindow.cull.flag(flagMenu.targets(), "none") }
}
