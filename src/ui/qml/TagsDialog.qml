// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// "Tags…" for a selection (Apple §7.10): every assignable tag with a check box (partly checked when only some of the
/// photos have it), a search field that offers to create a tag of that name. Changes go through the outbox.
Dialog {
    id: dialog

    property var fileIds: []
    /// tagId → Qt.Checked / Qt.Unchecked the user chose.
    property var changes: ({})
    /// tagId → how many of the photos had the tag when the dialog opened.
    property var usage: ({})

    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    width: Math.min(420, parent ? parent.width - 48 : 420)
    title: qsTr("Tags")
    standardButtons: Dialog.Cancel | Dialog.Ok

    function openFor(ids) {
        fileIds = ids
        changes = ({})
        usage = actions.tagUsage(ids)
        searchField.text = ""
        actions.loadAssignableTags()
        open()
    }

    function stateOf(tagId) {
        const key = String(tagId)
        if (changes[key] !== undefined)
            return changes[key]
        const n = usage[key] || 0
        return n === 0 ? Qt.Unchecked : n >= fileIds.length ? Qt.Checked : Qt.PartiallyChecked
    }

    /// Creates a tag; it comes back checked (`tagCreated`).
    function create(name) {
        if (name.trim().length > 0)
            actions.createTag(name.trim(), [])
    }

    function setState(tagId, state) {
        const next = Object.assign({}, changes)
        next[String(tagId)] = state
        changes = next
    }

    LabelActions {
        id: actions
        session: App.session
        onTagCreated: (tagId, name) => {
            if (dialog.opened) {
                dialog.setState(tagId, Qt.Checked)
                searchField.text = ""
            }
        }
    }
    TagModel {
        id: allTags
        session: App.session
        inUseOnly: false
    }

    onOpened: searchField.forceActiveFocus()
    onAccepted: {
        const add = []
        const remove = []
        for (const key in changes) {
            if (changes[key] === Qt.Checked)
                add.push(Number(key))
            else if (changes[key] === Qt.Unchecked)
                remove.push(Number(key))
        }
        if (add.length > 0 || remove.length > 0)
            actions.changeTags(fileIds, add, remove)
    }

    contentItem: ColumnLayout {
        spacing: Theme.spacingM
        Label {
            Layout.fillWidth: true
            text: qsTr("%n selected item(s)", "", dialog.fileIds.length)
            color: Theme.secondaryText
            font: Theme.smallFont
        }
        TextField {
            id: searchField
            Layout.fillWidth: true
            placeholderText: qsTr("Search or create a tag")
            Accessible.name: placeholderText // d8-quality
            selectByMouse: true
            onAccepted: {
                const name = text.trim()
                if (name.length === 0)
                    return
                const row = allTags.indexOfName(name)
                if (row >= 0) {
                    const tag = allTags.get(row)
                    dialog.setState(tag.tagId, dialog.stateOf(tag.tagId) === Qt.Checked ? Qt.Unchecked : Qt.Checked)
                    text = ""
                } else {
                    dialog.create(name)
                }
            }
        }
        ItemDelegate {
            Layout.fillWidth: true
            readonly property string name: searchField.text.trim()
            visible: name.length > 0 && allTags.indexOfName(name) < 0 && allTags.count >= 0
            text: qsTr("Create Tag “%1”").arg(name)
            icon.name: Theme.iconName("add")
            icon.source: Theme.iconSource("add")
            enabled: !actions.refreshing
            onClicked: dialog.create(name)
        }
        ListView {
            id: list
            Layout.fillWidth: true
            Layout.preferredHeight: 280
            clip: true
            model: allTags
            ScrollBar.vertical: ScrollBar {}
            delegate: CheckDelegate {
                id: row
                focusPolicy: Qt.StrongFocus // d8-quality: Tab reaches the tags, Space toggles
                required property var tagId
                required property string name
                required property string tagColor
                readonly property bool matches: searchField.text.trim().length === 0
                                                || name.toLowerCase().indexOf(searchField.text.trim().toLowerCase()) >= 0
                width: list.width
                height: matches ? implicitHeight : 0
                visible: matches
                text: name
                tristate: true
                checkState: dialog.stateOf(tagId)
                nextCheckState: function() { return checkState === Qt.Checked ? Qt.Unchecked : Qt.Checked }
                onClicked: dialog.setState(tagId, checkState)
            }
            Label {
                anchors.centerIn: parent
                visible: allTags.count === 0
                text: actions.refreshing ? qsTr("Loading…") : qsTr("No tags yet. Type a name to create one.")
                color: Theme.secondaryText
            }
        }
    }
}
