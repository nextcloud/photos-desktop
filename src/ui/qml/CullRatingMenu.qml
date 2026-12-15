// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import Nextcloud.Photos.Core

/// Rating ▸ (Apple §15.2): the same commands as the keys 1–5 and 0. Not key equivalents on purpose (a bare digit in a
/// menu would fire while typing in the search field); Image ▸ and the context menu list them.
Menu {
    id: ratingMenu
    /// Returns the file ids to rate.
    property var targets: function() { return [] }
    title: qsTr("Rating")
    enabled: !!AppWindow.cull && !!App.session
    Repeater {
        model: 5
        delegate: MenuItem {
            required property int index
            text: "★".repeat(index + 1)
            onTriggered: AppWindow.cull.rate(ratingMenu.targets(), index + 1)
        }
    }
    MenuSeparator {}
    MenuItem { text: qsTr("No Rating"); onTriggered: AppWindow.cull.rate(ratingMenu.targets(), 0) }
}
