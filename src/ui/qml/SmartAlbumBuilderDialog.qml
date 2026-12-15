// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// The smart album builder (SPEC-2026-11-27 §7.1 row §16.4, Apple §16.4.1): a name, All / Any / None of the conditions (each one
/// "is" or "is not"), order and limit, with the live count and the first photos.
Dialog {
    id: dialog
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(parent ? parent.width - 48 : 720, 720)
    height: Math.min(parent ? parent.height - 48 : 640, 640)
    modal: true
    title: builder.albumId.length > 0 ? qsTr("Edit Smart Album") : qsTr("New Smart Album")
    standardButtons: Dialog.Cancel | Dialog.Save

    readonly property alias builder: builder
    signal saved(string albumId, string name)

    function openNew() {
        builder.startNew()
        open()
        nameField.forceActiveFocus()
    }
    function openAlbum(id) {
        if (builder.load(id))
            open()
    }

    SmartAlbumBuilder {
        id: builder
        session: App.session
    }

    Component.onCompleted: {
        const save = standardButton(Dialog.Save)
        if (save) save.enabled = Qt.binding(() => builder.canSave)
    }
    onAccepted: {
        const id = builder.save()
        if (id.length > 0)
            saved(id, builder.name)
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: Theme.spacingL

        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.spacingM
            Label { text: qsTr("Name:") }
            TextField {
                id: nameField
                Layout.fillWidth: true
                placeholderText: qsTr("Smart album name")
                Accessible.name: placeholderText
                text: builder.name
                onTextEdited: builder.name = text
            }
        }

        RowLayout {
            spacing: Theme.spacingS
            Label { text: qsTr("Include photos that match") }
            ComboBox {
                id: matchBox
                model: [qsTr("all"), qsTr("any"), qsTr("none")]
                readonly property var keys: ["all", "any", "none"]
                currentIndex: keys.indexOf(builder.match)
                onActivated: index => builder.match = keys[index]
            }
            Label { text: qsTr("of these conditions:") }
        }

        ListView {
            id: conditionList
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: Theme.spacingS
            model: builder.conditions
            ScrollBar.vertical: ScrollBar {}
            delegate: RowLayout {
                id: row
                required property var modelData
                required property int index
                width: conditionList.width - 12
                spacing: Theme.spacingS

                Label {
                    textFormat: Text.PlainText
                    Layout.preferredWidth: 130
                    Layout.maximumWidth: 130
                    elide: Text.ElideRight
                    text: {
                        const types = builder.conditionTypes
                        for (let i = 0; i < types.length; ++i)
                            if (types[i].type === row.modelData.type) return types[i].label
                        return row.modelData.type === "group" ? qsTr("Group") : row.modelData.type
                    }
                }
                ComboBox {
                    visible: row.modelData.editable
                    Layout.preferredWidth: 96
                    model: row.modelData.type === "dateRange" || row.modelData.type === "withinLastDays" || row.modelData.type === "olderThanDays"
                           || row.modelData.type === "favorite" ? [qsTr("yes"), qsTr("no")] : [qsTr("is"), qsTr("is not")]
                    currentIndex: row.modelData.negated ? 1 : 0
                    onActivated: index => builder.setConditionField(row.index, "negated", index === 1)
                }
                // Names the library knows, or typed.
                ComboBox {
                    visible: ["place", "person", "tag", "album"].indexOf(row.modelData.type) >= 0
                    Layout.fillWidth: true
                    editable: true
                    model: row.modelData.type === "place" ? builder.places : row.modelData.type === "person" ? builder.people
                           : row.modelData.type === "tag" ? builder.tags : builder.albums
                    editText: row.modelData.value
                    onAccepted: builder.setConditionField(row.index, "value", editText)
                    onActivated: index => builder.setConditionField(row.index, "value", textAt(index))
                    Component.onCompleted: editText = row.modelData.value
                    onActiveFocusChanged: if (!activeFocus && editText !== row.modelData.value) builder.setConditionField(row.index, "value", editText)
                }
                // create-finish: cameras and lenses the library has, or typed (make, model or name contains it).
                ComboBox {
                    visible: row.modelData.type === "camera" || row.modelData.type === "lens"
                    Layout.fillWidth: true
                    editable: true
                    model: row.modelData.type === "camera" ? builder.cameras : builder.lenses
                    // The typed text stays when the suggestions arrive (they would otherwise show their first entry).
                    currentIndex: model.indexOf(row.modelData.value)
                    onModelChanged: editText = row.modelData.value
                    onAccepted: builder.setConditionField(row.index, "value", editText)
                    onActivated: index => builder.setConditionField(row.index, "value", textAt(index))
                    Component.onCompleted: editText = row.modelData.value
                    onActiveFocusChanged: if (!activeFocus && editText !== row.modelData.value) builder.setConditionField(row.index, "value", editText)
                }
                TextField {
                    visible: ["folder", "name", "text"].indexOf(row.modelData.type) >= 0
                    Layout.fillWidth: true
                    placeholderText: row.modelData.type === "folder" ? "/Photos/Camera" : ""
                    Accessible.name: row.modelData.type === "folder" ? qsTr("Folder") : qsTr("Value")
                    text: row.modelData.value
                    onEditingFinished: if (text !== row.modelData.value) builder.setConditionField(row.index, "value", text)
                }
                ComboBox {
                    visible: row.modelData.type === "mediaType"
                    Layout.fillWidth: true
                    readonly property var keys: ["photo", "video", "livePhoto", "screenshot", "raw"]
                    model: [qsTr("Photo"), qsTr("Video"), qsTr("Live Photo"), qsTr("Screenshot"), qsTr("RAW")]
                    currentIndex: Math.max(0, keys.indexOf(row.modelData.value))
                    onActivated: index => builder.setConditionField(row.index, "value", keys[index])
                }
                TextField {
                    visible: row.modelData.type === "dateRange"
                    Layout.preferredWidth: 110
                    placeholderText: "2024-01-01"
                    Accessible.name: qsTr("Date")
                    text: row.modelData.date
                    inputMask: "9999-99-99"
                    onEditingFinished: builder.setConditionField(row.index, "date", text)
                }
                Label { visible: row.modelData.type === "dateRange"; text: "–" }
                TextField {
                    visible: row.modelData.type === "dateRange"
                    Layout.preferredWidth: 110
                    placeholderText: "2024-12-31"
                    Accessible.name: qsTr("End date")
                    text: row.modelData.dateTo
                    inputMask: "9999-99-99"
                    onEditingFinished: builder.setConditionField(row.index, "dateTo", text)
                }
                SpinBox {
                    visible: row.modelData.type === "withinLastDays" || row.modelData.type === "olderThanDays"
                    from: 1
                    to: 36500
                    editable: true
                    value: row.modelData.days
                    onValueModified: builder.setConditionField(row.index, "days", value)
                }
                Label {
                    visible: row.modelData.type === "withinLastDays" || row.modelData.type === "olderThanDays"
                    text: qsTr("days")
                }
                Label {
                    textFormat: Text.PlainText
                    visible: !row.modelData.editable
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                    color: Theme.secondaryText
                    text: row.modelData.label
                }
                Item {
                    Layout.fillWidth: true
                    visible: ["favorite", "dateRange", "withinLastDays", "olderThanDays"].indexOf(row.modelData.type) >= 0
                }
                IconToolButton {
                    iconId: "close"
                    ToolTip.text: qsTr("Remove Condition")
                    ToolTip.visible: hovered || visualFocus
                    Accessible.name: ToolTip.text
                    onClicked: builder.removeCondition(row.index)
                }
            }
        }

        RowLayout {
            spacing: Theme.spacingM
            IconButton {
                text: qsTr("Add Condition")
                iconId: "add"
                onClicked: addMenu.popup()
                Menu {
                    id: addMenu
                    Repeater {
                        model: builder.conditionTypes
                        delegate: MenuItem {
                            required property var modelData
                            text: modelData.label
                            onTriggered: builder.addCondition(modelData.type)
                        }
                    }
                }
            }
            Item { Layout.fillWidth: true }
            Label { text: qsTr("Order:") }
            ComboBox {
                model: [qsTr("Newest first"), qsTr("Oldest first")]
                currentIndex: builder.newestFirst ? 0 : 1
                onActivated: index => builder.newestFirst = index === 0
            }
            Label { text: qsTr("Limit:") }
            SpinBox {
                from: 0
                to: 100000
                editable: true
                value: builder.limit
                textFromValue: value => value === 0 ? qsTr("None") : String(value)
                valueFromText: text => text === qsTr("None") ? 0 : parseInt(text) || 0
                onValueModified: builder.limit = value
            }
        }

        Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Theme.separator }

        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.spacingM
            BusyIndicator { implicitWidth: 20; implicitHeight: 20; running: builder.counting; visible: running }
            Label {
                text: builder.counting ? qsTr("Counting…") : qsTr("%n matching item(s)", "", builder.count)
                font: Theme.sectionFont
            }
            // create-finish: camera conditions count what has been read so far.
            Label {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                visible: builder.cameraNote.length > 0
                elide: Text.ElideRight
                color: Theme.secondaryText
                font: Theme.smallFont
                text: builder.cameraNote
            }
            Item { Layout.fillWidth: true; visible: builder.cameraNote.length === 0 }
        }
        Row {
            Layout.fillWidth: true
            Layout.preferredHeight: 64
            spacing: Theme.spacingXs
            clip: true
            Repeater {
                model: builder.firstIds
                delegate: Image {
                    required property var modelData
                    width: 64
                    height: 64
                    fillMode: Image.PreserveAspectCrop
                    asynchronous: true
                    sourceSize: Qt.size(128, 128)
                    source: "image://photos/" + modelData + "/256"
                    Rectangle { anchors.fill: parent; z: -1; color: Theme.placeholder }
                }
            }
        }
    }
}
