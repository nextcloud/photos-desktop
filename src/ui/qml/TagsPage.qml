// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// Utilities › Tags (Apple §7.10): the system tags used on photos, with counts and covers; a tag opens its photos.
Page {
    id: page
    readonly property var grid: null

    background: Rectangle { color: Theme.contentBackground }

    LabelActions {
        id: actions
        session: App.session
    }
    TagModel {
        id: tags
        session: App.session
        inUseOnly: true
    }

    function openTag(tagId, name) {
        actions.refreshTag(tagId)
        StackView.view.push(tagPage, { title: name, source: "tag", key: String(tagId), sectionHeaders: true,
                                       emptyText: qsTr("No photos with this tag are in your library yet.") })
    }

    /// A tag by its name (a link from outside names it): now, or once the tags are here.
    property string pendingTagName: ""
    function openTagNamed(name) {
        const row = tags.indexOfName(name)
        if (row >= 0) {
            pendingTagName = ""
            openTag(tags.get(row).tagId, tags.get(row).name)
        } else {
            pendingTagName = name
            pendingTimer.restart()
        }
    }
    Connections {
        target: tags
        function onCountChanged() { if (page.pendingTagName.length > 0) page.openTagNamed(page.pendingTagName) }
    }
    Timer {
        id: pendingTimer
        interval: 4000
        onTriggered: {
            if (page.pendingTagName.length > 0)
                Notifier.showMessage(qsTr("There is no tag named “%1” in your library.").arg(page.pendingTagName))
            page.pendingTagName = ""
        }
    }

    Component { id: tagPage; CollectionPage {} }

    header: PageHeader {
        title: qsTr("Tags")
        subtitle: tags.count > 0 ? qsTr("%n tag(s)", "", tags.count) : ""
        HeaderButton {
            text: qsTr("Refresh")
            iconId: "refresh"
            enabled: !actions.refreshing
            onClicked: actions.refreshLabels(true)
        }
    }

    GridView {
        id: gridView
        anchors.fill: parent
        anchors.margins: Theme.margin
        anchors.rightMargin: Theme.margin - 12
        clip: true
        model: tags
        readonly property int columns: Math.max(2, Math.floor(width / 190))
        cellWidth: Math.floor(width / columns)
        cellHeight: cellWidth + 56
        focus: true
        keyNavigationEnabled: true
        ScrollBar.vertical: ScrollBar {}
        delegate: AlbumCard {
            id: tagCard
            required property var tagId
            required property string name
            required property int itemCount
            required property var cover
            required property string coverEtag
            required property string tagColor
            width: gridView.cellWidth - 12
            height: gridView.cellHeight - 12
            cardTitle: name
            cardSubtitle: qsTr("%n photo(s)", "", itemCount)
            coverFileId: cover
            coverEtagValue: coverEtag
            placeholderIcon: "tag"
            onOpened: page.openTag(tagId, name)
            Rectangle {
                // The tag's colour, when the server has one.
                visible: tagCard.tagColor.length > 0
                x: 8
                y: 8
                width: 14
                height: 14
                radius: height / 2
                color: tagCard.tagColor.length > 0 ? tagCard.tagColor : "transparent"
                border.color: "white"
                border.width: 2
            }
        }
    }

    ColumnLayout {
        anchors.centerIn: parent
        width: Math.min(parent.width - 48, 420)
        visible: tags.count === 0 && !busy.running
        spacing: Theme.spacingL
        Icon {
            Layout.alignment: Qt.AlignHCenter
            iconId: "tag"
            size: 56
            color: Theme.tertiaryText
        }
        Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            text: qsTr("No tags yet")
            font: Theme.titleFont
        }
        Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            color: Theme.secondaryText
            text: qsTr("Select photos and choose “Tags…” from their menu to tag them.")
        }
    }
    BusyIndicator {
        id: busy
        anchors.centerIn: parent
        running: actions.refreshing && tags.count === 0
        visible: running
    }

    Component.onCompleted: actions.refreshLabels(false)
}
