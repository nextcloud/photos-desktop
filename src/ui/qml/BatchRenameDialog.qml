// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos

/// Rename… (SPEC-2026-11-27 §7.1 row §16.4.2, Apple §16.4.2): a pattern with token buttons and a start number, the new names
/// previewed before anything changes.
Dialog {
    id: dialog
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(parent ? parent.width - 48 : 640, 640)
    height: Math.min(parent ? parent.height - 48 : 560, 560)
    modal: true
    title: qsTr("Rename %n Item(s)", "", fileIds.length)
    standardButtons: Dialog.Cancel | Dialog.Ok

    required property var fixes
    property var fileIds: []
    property var preview: []
    readonly property int changedCount: preview.filter(p => p.changed).length

    function openFor(ids) {
        fileIds = ids
        patternField.text = "{date} {counter}"
        startBox.value = 1
        refresh()
        open()
        patternField.forceActiveFocus()
    }
    function setPattern(text) {
        patternField.text = text
        refresh()
    }
    function refresh() { preview = fixes.renamePreview(fileIds, patternField.text, startBox.value) }

    Component.onCompleted: {
        const ok = standardButton(Dialog.Ok)
        if (ok) {
            ok.text = qsTr("Rename")
            ok.enabled = Qt.binding(() => dialog.changedCount > 0)
        }
    }
    onAccepted: fixes.rename(fileIds, patternField.text, startBox.value)

    Timer { id: debounce; interval: 150; onTriggered: dialog.refresh() }

    ColumnLayout {
        anchors.fill: parent
        spacing: Theme.spacingL
        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.spacingM
            Label { text: qsTr("Pattern:") }
            TextField {
                id: patternField
                Layout.fillWidth: true
                onTextChanged: debounce.restart()
            }
            Label { text: qsTr("Start at:") }
            SpinBox {
                id: startBox
                from: 0
                to: 999999
                editable: true
                value: 1
                onValueModified: debounce.restart()
            }
        }
        Flow {
            Layout.fillWidth: true
            spacing: Theme.spacingXs
            Repeater {
                model: dialog.fixes.tokens
                delegate: Button {
                    required property string modelData
                    text: modelData
                    flat: true
                    onClicked: {
                        patternField.insert(patternField.cursorPosition, modelData)
                        patternField.forceActiveFocus()
                    }
                }
            }
        }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: Theme.secondaryText
            font: Theme.smallFont
            text: qsTr("The counter follows the capture time; {counter:4} gives four digits. The extension stays, a Live Photo's video gets the same name, and names already taken get “ (2)”.")
        }
        ListView {
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: dialog.preview
            ScrollBar.vertical: ScrollBar {}
            delegate: RowLayout {
                id: rowDelegate
                required property var modelData
                width: list.width - 12
                spacing: Theme.spacingM
                Label { textFormat: Text.PlainText; Layout.preferredWidth: (list.width - 40) / 2; elide: Text.ElideMiddle; color: Theme.secondaryText; text: rowDelegate.modelData.oldName }
                Label { text: "→"; color: Theme.tertiaryText }
                Label {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    elide: Text.ElideMiddle
                    text: rowDelegate.modelData.newName
                    font.weight: rowDelegate.modelData.changed ? Font.DemiBold : Font.Normal
                }
            }
        }
        Label {
            textFormat: Text.PlainText
            color: Theme.secondaryText
            text: dialog.preview.length < dialog.fileIds.length
                  ? qsTr("%1 of %2 can be renamed (only your own files).").arg(dialog.preview.length).arg(dialog.fileIds.length)
                  : qsTr("%n name(s) change.", "", dialog.changedCount)
        }
    }
}
