// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// The uploads in a page's header (Apple §19.2 "upload when needed"): only while uploads run, when some failed, and
/// for a moment after they finished; a gauge shows the progress. Opens the transfers view.
HeaderButton {
    id: button

    property bool recentlyFinished: false

    text: Uploads.summary.length > 0 ? Uploads.summary : qsTr("Uploads")
    iconId: Uploads.running || Uploads.failedCount > 0 || !recentlyFinished ? "transfers" : "check"
    primary: Uploads.running
    visible: Uploads.running || Uploads.failedCount > 0 || recentlyFinished
    onClicked: AppWindow.uploadController.showTransfers(button)

    Connections {
        target: Uploads
        function onBatchFinished(done, failed) {
            button.recentlyFinished = true
            finishedTimer.restart()
        }
    }
    Timer {
        id: finishedTimer
        interval: 2500
        onTriggered: button.recentlyFinished = false
    }

    // The gauge: a thin bar along the bottom edge.
    Rectangle {
        visible: Uploads.running
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: Theme.spacingXs
        height: 3
        radius: 1.5
        color: Theme.placeholder
        Rectangle {
            width: parent.width * Uploads.fraction
            height: parent.height
            radius: parent.radius
            color: Theme.accent
            Behavior on width { NumberAnimation { duration: Motion.fast } }
        }
    }
    // Something failed: a red dot.
    Rectangle {
        visible: Uploads.failedCount > 0 && !Uploads.running
        width: 8
        height: 8
        radius: height / 2
        color: Theme.danger
        anchors.top: parent.top
        anchors.right: parent.right
        anchors.margins: Theme.spacingXs
    }
}
