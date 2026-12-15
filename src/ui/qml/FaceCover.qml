// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Effects
import Nextcloud.Photos

/// A person's cover: the face of the cover photo in a circle (Apple PE-2: the detection box with a margin factor of 1.4).
Item {
    id: root

    property var fileId: 0
    property string etag
    /// The face in fractions (0–1) of the image; empty for the whole photo.
    property rect faceBox
    property bool hovered: false

    implicitWidth: 120
    implicitHeight: 120

    Rectangle {
        id: disc
        anchors.fill: parent
        radius: width / 2
        color: Theme.placeholder
        clip: true
        // Round with the hardware renderers; a rounded-corner square with the software renderer (no shader effects).
        layer.enabled: GraphicsInfo.api !== GraphicsInfo.Software
        layer.effect: MultiEffect {
            maskEnabled: true
            maskSource: discMask
            maskThresholdMin: 0.5
            maskSpreadAtMin: 1
        }

        Image {
            id: photo
            readonly property bool hasBox: root.faceBox.width > 0 && root.faceBox.height > 0
            readonly property real iw: implicitWidth
            readonly property real ih: implicitHeight
            readonly property real side: iw <= 0 || ih <= 0 ? 1
                                         : hasBox ? Math.max(root.faceBox.width * iw, root.faceBox.height * ih) * 1.4
                                                  : Math.min(iw, ih)
            readonly property real factor: root.width / Math.max(1, side)
            visible: root.fileId > 0
            // A face is a small part of the photo: crop it from the large preview.
            readonly property int bucket: hasBox ? 1024 : 256
            source: root.fileId > 0 ? "image://photos/" + root.fileId + "/" + bucket + "?etag=" + encodeURIComponent(root.etag) : ""
            sourceSize: Qt.size(bucket, bucket)
            asynchronous: true
            smooth: true
            width: iw * factor
            height: ih * factor
            x: hasBox ? root.width / 2 - (root.faceBox.x + root.faceBox.width / 2) * width : (root.width - width) / 2
            y: hasBox ? root.height / 2 - (root.faceBox.y + root.faceBox.height / 2) * height : (root.height - height) / 2
            opacity: status === Image.Ready ? 1 : 0
            Behavior on opacity { NumberAnimation { duration: Motion.fade } }
        }
        Icon {
            anchors.centerIn: parent
            visible: !(root.fileId > 0)
            iconId: "people"
            size: root.width * 0.36
            color: Theme.tertiaryText
        }
        Rectangle {
            anchors.fill: parent
            color: root.hovered ? Qt.rgba(0, 0, 0, 0.08) : "transparent"
        }
    }
    Rectangle {
        id: discMask
        visible: false
        width: root.width
        height: root.height
        radius: width / 2
        layer.enabled: true
    }
}
