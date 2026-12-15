// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

/// The rating and flag of a photo as a small pill (viewer corner, filmstrip, culling view; Apple §15.2).
Rectangle {
    id: badge
    /// `CullActions.mark()`: {rating, flag, stars, empty}.
    property var mark: ({})
    property bool showStars: true
    property real size: 13

    visible: !!mark && !mark.empty && (mark.flag !== "none" || showStars)
    implicitWidth: row.implicitWidth + 16
    implicitHeight: Math.max(row.implicitHeight + 4, size + 8)
    radius: height / 2
    color: Theme.badgeBackground

    RowLayout {
        id: row
        anchors.centerIn: parent
        spacing: Theme.spacingXs
        Rectangle {
            visible: !!badge.mark && badge.mark.flag !== "none"
            Layout.preferredWidth: badge.size + 2
            Layout.preferredHeight: badge.size + 2
            radius: width / 2
            color: badge.mark && badge.mark.flag === "pick" ? "#34c759" : "#ff453a"
            Label {
                textFormat: Text.PlainText
                anchors.centerIn: parent
                text: badge.mark && badge.mark.flag === "pick" ? "✓" : "✕"
                color: Theme.overlayText
                font.pixelSize: badge.size - 2
                font.bold: true
            }
        }
        Label {
            textFormat: Text.PlainText
            visible: badge.showStars && !!badge.mark && badge.mark.rating > 0
            text: badge.mark ? badge.mark.stars || "" : ""
            color: Theme.overlayStar
            font.pixelSize: badge.size
        }
    }
    Accessible.name: badge.mark ? badge.mark.text || "" : ""
}
