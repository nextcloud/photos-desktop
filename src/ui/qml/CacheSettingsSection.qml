// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// d8-quality: Settings › Storage › Previews (SPEC §5.5, Apple §18.2.3): what the previews take, the limit, and that the
/// photos that matter (recently viewed, favourites, covers, memories) are kept longest.
ColumnLayout {
    id: section
    Layout.fillWidth: true
    spacing: Theme.spacingM

    CacheSettingsModel {
        id: cache
        session: App.session
    }

    Label {
        Layout.topMargin: Theme.spacingM
        text: qsTr("Previews")
        font: Theme.sectionFont
        Accessible.role: Accessible.Heading
    }
    RowLayout {
        Layout.fillWidth: true
        spacing: Theme.spacingXl
        Label {
            id: limitLabel
            Layout.fillWidth: true
            text: qsTr("Space for previews")
        }
        ComboBox {
            id: limitBox
            textRole: "text"
            valueRole: "bytes"
            model: cache.choices
            Accessible.name: limitLabel.text
            Component.onCompleted: currentIndex = Math.max(0, indexOfValue(cache.setting))
            onActivated: cache.setLimit(currentValue)
        }
    }
    Label {
        textFormat: Text.PlainText
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        color: Theme.secondaryText
        font: Theme.smallFont
        text: cache.measuring && cache.usageBytes === 0 ? qsTr("Measuring…")
              : qsTr("%1, up to %2").arg(App.formatBytes(cache.usageBytes)).arg(App.formatBytes(cache.limitBytes))
    }
    Label {
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        color: Theme.secondaryText
        font: Theme.smallFont
        text: qsTr("When the space is used up, the photos you looked at lately, favorites, covers and memories are kept longest; thumbnails are never pushed out by large previews.")
    }
}
