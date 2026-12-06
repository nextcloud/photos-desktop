// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import Nextcloud.Photos

/// A strip of thumbnails to jump between photos (the culling view, Apple §16.5.2; the viewer): the current photo outlined
/// and kept in the middle, rating and flag on each, rejected ones dimmed. Not in the Tab order: the arrow keys of the
/// view around it move through the same photos.
Rectangle {
    id: strip

    /// The photos (a `MediaModel`: `fileId` role, `previewSource(index, size)`).
    property var model
    property int current: 0
    property int thumbSize: 72
    property bool showMarks: true
    readonly property bool hovered: stripHover.hovered
    readonly property alias list: thumbList
    signal activated(int index)

    implicitHeight: thumbSize + thumbList.topMargin + thumbList.bottomMargin
    color: "#101010"

    HoverHandler { id: stripHover }

    ListView {
        id: thumbList
        anchors.fill: parent
        model: strip.model
        orientation: ListView.Horizontal
        currentIndex: strip.current
        spacing: Theme.spacingXs
        leftMargin: Theme.spacingM
        rightMargin: Theme.spacingM
        topMargin: Theme.spacingS
        bottomMargin: Theme.spacingS
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        cacheBuffer: 600
        keyNavigationEnabled: false
        // The current photo stays in the middle (except at the ends of the list).
        highlightRangeMode: ListView.ApplyRange
        preferredHighlightBegin: (width - strip.thumbSize) / 2
        preferredHighlightEnd: (width + strip.thumbSize) / 2
        highlightMoveDuration: 150
        highlightFollowsCurrentItem: true
        // The range moves with the width, the view only with the current item: centre again once laid out.
        function recenter() {
            if (width > 0 && currentIndex >= 0)
                positionViewAtIndex(currentIndex, ListView.Center)
        }
        onWidthChanged: Qt.callLater(recenter)
        onCountChanged: Qt.callLater(recenter)
        onVisibleChanged: if (visible) Qt.callLater(recenter)

        delegate: Item {
            id: thumb
            required property int index
            required property var fileId
            readonly property var mark: {
                if (!(strip.showMarks && AppWindow.cull))
                    return {}
                void AppWindow.cull.actions.revision
                return AppWindow.cull.actions.mark(fileId)
            }
            width: strip.thumbSize
            height: strip.thumbSize
            Image {
                anchors.fill: parent
                source: strip.model ? strip.model.previewSource(thumb.index, 256) : ""
                fillMode: Image.PreserveAspectCrop
                asynchronous: true
                sourceSize: Qt.size(strip.thumbSize * 2, strip.thumbSize * 2)
                opacity: thumb.mark.flag === "reject" ? 0.4 : 1
            }
            Rectangle {
                anchors.fill: parent
                color: "transparent"
                border.width: thumb.index === thumbList.currentIndex ? 3 : 0
                border.color: Theme.accent
            }
            CullMarkBadge {
                anchors.left: parent.left
                anchors.bottom: parent.bottom
                anchors.margins: 3
                mark: thumb.mark
                size: 9
            }
            MouseArea {
                anchors.fill: parent
                cursorShape: Qt.PointingHandCursor
                onClicked: strip.activated(thumb.index)
            }
        }
    }
}
