// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// Settings › Organize (SPEC-2026-11-27 §7.1 row §16.4, Apple §16.4.4): folder rules that move newly uploaded photos into date
/// folders or add them to an album, after each sync, one device at a time; with "Run Rules Now" and the log.
ColumnLayout {
    id: page
    spacing: Theme.spacingL

    readonly property alias rules: rules

    FolderRuleModel {
        id: rules
        session: App.session
        onMessage: text => status.text = text
    }

    Label { text: qsTr("Folder Rules"); font: Theme.headingFont }
    Label {
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        color: Theme.secondaryText
        text: qsTr("After each sync, photos that arrive in a folder are sorted into year and month folders or added to an album. Only one of your devices runs the rules at a time.")
    }

    Repeater {
        model: rules.rules
        delegate: Frame {
            id: frameDelegate
            required property var modelData
            Layout.fillWidth: true
            RowLayout {
                anchors.fill: parent
                spacing: Theme.spacingM
                Switch {
                    checked: frameDelegate.modelData.enabled
                    onToggled: rules.setEnabled(frameDelegate.modelData.id, checked)
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 0
                    Label { textFormat: Text.PlainText; Layout.fillWidth: true; elide: Text.ElideRight; text: frameDelegate.modelData.name || frameDelegate.modelData.summary; font: Theme.sectionFont }
                    Label {
                        textFormat: Text.PlainText
                        Layout.fillWidth: true
                        elide: Text.ElideRight
                        color: Theme.secondaryText
                        font: Theme.smallFont
                        text: frameDelegate.modelData.summary + (frameDelegate.modelData.includesExisting ? " · " + qsTr("also photos already there") : "")
                    }
                }
                Button { text: qsTr("Edit…"); onClicked: editor.openRule(frameDelegate.modelData) }
                Button { text: qsTr("Delete"); onClicked: rules.removeRule(frameDelegate.modelData.id) }
            }
        }
    }
    Label {
        visible: rules.rules.length === 0
        color: Theme.secondaryText
        text: qsTr("No folder rules yet.")
    }
    RowLayout {
        spacing: Theme.spacingM
        IconButton {
            text: qsTr("Add Rule…")
            iconId: "add"
            onClicked: editor.openRule({})
        }
        Button {
            text: qsTr("Run Rules Now")
            enabled: !rules.running && rules.rules.length > 0
            onClicked: rules.runNow()
        }
        BusyIndicator { implicitWidth: 20; implicitHeight: 20; running: rules.running; visible: running }
        Label { id: status; textFormat: Text.PlainText; Layout.fillWidth: true; elide: Text.ElideRight; color: Theme.secondaryText }
    }

    //: Section heading, noun: the list of what the folder rules did
    Label { Layout.topMargin: Theme.spacingM; text: qsTr("Log"); font: Theme.sectionFont; visible: rules.log.length > 0 }
    Repeater {
        model: rules.log
        delegate: Label {
            textFormat: Text.PlainText
            required property var modelData
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            font: Theme.smallFont
            color: modelData.error ? Theme.danger : Theme.secondaryText
            text: new Date(modelData.ranAt * 1000).toLocaleString(Qt.locale(), Locale.ShortFormat) + " · "
                  + (modelData.error ? modelData.error
                                     : qsTr("%1: %n item(s)", "", modelData.count).arg(modelData.ruleName))
                  + (modelData.device ? " · " + modelData.device : "")
        }
    }

    Dialog {
        id: editor
        parent: Overlay.overlay // not in the layout
        anchors.centerIn: parent // qmllint disable Quick.layout-positioning
        width: Math.min(parent ? parent.width - 32 : 520, 520) // qmllint disable Quick.layout-positioning
        modal: true
        title: rule.id ? qsTr("Edit Folder Rule") : qsTr("New Folder Rule")
        standardButtons: Dialog.Cancel | Dialog.Save
        property var rule: ({})
        readonly property var draft: ({
            id: rule.id || "", createdAt: rule.createdAt || 0, enabled: rule.enabled === undefined ? true : rule.enabled,
            name: nameField.text, folder: folderBox.editText, action: actionBox.currentIndex === 0 ? "moveToDateFolders" : "addToAlbum",
            pattern: patternBox.keys[patternBox.currentIndex], album: albumField.text,
            includeSubfolders: subfolders.checked, includesExisting: existing.checked
        })
        property int previewCount: 0

        function openRule(r) {
            rule = r
            nameField.text = r.name || ""
            folderBox.model = rules.knownFolders(300)
            folderBox.editText = r.folder || ""
            actionBox.currentIndex = r.action === "addToAlbum" ? 1 : 0
            patternBox.currentIndex = Math.max(0, patternBox.keys.indexOf(r.pattern || "{year}/{month}"))
            albumField.text = r.album || ""
            subfolders.checked = !!r.includeSubfolders
            existing.checked = !!r.includesExisting
            open()
            previewTimer.restart()
        }
        onDraftChanged: previewTimer.restart()
        onAccepted: rules.saveRule(draft)
        Timer { id: previewTimer; interval: 250; onTriggered: editor.previewCount = rules.preview(editor.draft) }

        GridLayout {
            anchors.fill: parent
            columns: 2
            columnSpacing: Theme.spacingL
            rowSpacing: Theme.spacingM
            Label { text: qsTr("Name:") }
            //: Placeholder of a field that may stay empty
            TextField { id: nameField; Layout.fillWidth: true; placeholderText: qsTr("Optional") }
            Label { text: qsTr("When photos arrive in:") }
            ComboBox { id: folderBox; Layout.fillWidth: true; editable: true }
            Label { text: qsTr("Then:") }
            ComboBox {
                id: actionBox
                Layout.fillWidth: true
                model: [qsTr("Move them into date folders"), qsTr("Add them to an album")]
            }
            Label { text: qsTr("Folders:"); visible: actionBox.currentIndex === 0 }
            ComboBox {
                id: patternBox
                visible: actionBox.currentIndex === 0
                Layout.fillWidth: true
                readonly property var keys: ["{year}/{month}", "{year}/{year}-{month}", "{year}/{month}/{day}", "{year}"]
                model: [qsTr("Year/Month (2024/06)"), qsTr("Year/Year-Month (2024/2024-06)"), qsTr("Year/Month/Day (2024/06/14)"), qsTr("Year (2024)")]
            }
            Label { text: qsTr("Album:"); visible: actionBox.currentIndex === 1 }
            TextField {
                id: albumField
                visible: actionBox.currentIndex === 1
                Layout.fillWidth: true
                placeholderText: qsTr("Created when missing")
                Accessible.name: placeholderText
            }
            Item { implicitWidth: 1; visible: actionBox.currentIndex === 1 }
            CheckBox { id: subfolders; visible: actionBox.currentIndex === 1; text: qsTr("Also from folders below it") }
            Item { implicitWidth: 1 }
            CheckBox { id: existing; text: qsTr("Also photos that are there already") }
            Item { implicitWidth: 1 }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: Theme.secondaryText
                text: qsTr("Right now this rule would act on %n item(s).", "", editor.previewCount)
            }
        }
    }
}
