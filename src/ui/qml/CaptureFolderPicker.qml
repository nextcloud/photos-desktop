// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// Choose a folder on your Nextcloud (SPEC-2026-11-27 §8.4, SPEC §7.17.1): a breadcrumb, the subfolders of the folder shown, "New
/// Folder". Used by the Upload dialog and for the backup's destination. `chosen(path)` when the user picks one.
Dialog {
    id: picker

    property string startPath: "/"
    property string acceptText: qsTr("Choose")
    /// Folders the timeline shows (marked in the list; the backup warns about others).
    property var timelineFolders: []
    signal chosen(string path)

    modal: true
    title: qsTr("Choose a Folder")
    width: Math.min(520, parent ? parent.width - 48 : 520)
    height: Math.min(520, parent ? parent.height - 48 : 520)
    anchors.centerIn: parent
    padding: 0
    topPadding: 0

    function inTimeline(path) {
        for (let i = 0; i < timelineFolders.length; ++i) {
            const root = timelineFolders[i]
            if (root === "/" || path === root || path.startsWith(root.endsWith("/") ? root : root + "/"))
                return true
        }
        return false
    }

    function openPath(path) { folders.open(path) }
    function startNewFolder(name) {
        newFolderRow.visible = true
        newName.text = name
    }
    function chooseCurrent() { chooseButton.clicked() }
    function createNow() { create.clicked() }

    onOpened: {
        newFolderRow.visible = false
        folders.session = App.session
        folders.open(startPath)
        list.forceActiveFocus()
    }

    CaptureFolderModel {
        id: folders
        session: picker.visible ? App.session : null
    }

    contentItem: ColumnLayout {
        spacing: 0

        // Breadcrumb and New Folder
        RowLayout {
            Layout.fillWidth: true
            Layout.margins: Theme.spacingXl
            spacing: Theme.spacingXs
            ToolButton {
                icon.source: Theme.iconSource("back")
                icon.name: Theme.iconName("back")
                enabled: folders.path !== "/"
                onClicked: folders.up()
                ToolTip.visible: hovered || visualFocus
                ToolTip.text: qsTr("Enclosing Folder")
                Accessible.name: qsTr("Enclosing Folder")
            }
            Flickable {
                id: crumbFlick
                Layout.fillWidth: true
                implicitHeight: crumbRow.implicitHeight
                contentWidth: crumbRow.implicitWidth
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                onContentWidthChanged: contentX = Math.max(0, contentWidth - width)
                Row {
                    id: crumbRow
                    spacing: 2
                    Repeater {
                        model: folders.crumbs
                        delegate: Row {
                            id: rowDelegate
                            required property var modelData
                            required property int index
                            spacing: 2
                            Label {
                                visible: rowDelegate.index > 0
                                anchors.verticalCenter: parent.verticalCenter
                                text: "›"
                                color: Theme.secondaryText
                            }
                            ToolButton {
                                text: rowDelegate.modelData.name
                                font.weight: rowDelegate.index === folders.crumbs.length - 1 ? Font.DemiBold : Font.Normal
                                onClicked: folders.open(rowDelegate.modelData.path)
                            }
                        }
                    }
                }
            }
            ToolButton {
                icon.source: Theme.iconSource("folder-new")
                icon.name: Theme.iconName("folder-new")
                text: qsTr("New Folder")
                display: AbstractButton.TextBesideIcon
                enabled: !!App.session && !folders.loading
                onClicked: {
                    newFolderRow.visible = true
                    newName.text = qsTr("New folder")
                    newName.selectAll()
                    newName.forceActiveFocus()
                }
            }
        }

        RowLayout {
            id: newFolderRow
            visible: false
            Layout.fillWidth: true
            Layout.leftMargin: Theme.spacingXl
            Layout.rightMargin: Theme.spacingXl
            Layout.bottomMargin: Theme.spacingM
            spacing: Theme.spacingM
            Icon { iconId: "folder"; size: 18; color: Theme.secondaryText }
            TextField {
                id: newName
                Layout.fillWidth: true
                onAccepted: create.clicked()
                Keys.onEscapePressed: newFolderRow.visible = false
            }
            Button {
                id: create
                text: qsTr("Create")
                enabled: folders.nameProblem(newName.text) === ""
                onClicked: {
                    folders.createFolder(newName.text)
                    newFolderRow.visible = false
                }
            }
        }

        Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Theme.separator }

        ListView {
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: folders.folders
            currentIndex: -1
            keyNavigationEnabled: true
            // Nothing chosen in a new listing: "Choose" takes the folder shown.
            onModelChanged: currentIndex = -1
            onCountChanged: currentIndex = -1
            ScrollBar.vertical: ScrollBar {}
            delegate: ItemDelegate {
                id: row
                required property var modelData
                required property int index
                width: ListView.view.width
                highlighted: ListView.isCurrentItem
                onClicked: list.currentIndex = index
                onDoubleClicked: folders.open(modelData.path)
                Keys.onReturnPressed: folders.open(modelData.path)
                contentItem: RowLayout {
                    spacing: Theme.spacingL
                    Icon { iconId: "folder"; size: 20; color: Theme.accent }
                    Label {
                        textFormat: Text.PlainText
                        Layout.fillWidth: true
                        text: row.modelData.name
                        elide: Text.ElideMiddle
                    }
                    Label {
                        visible: picker.timelineFolders.length > 0 && picker.inTimeline(row.modelData.path)
                        text: qsTr("In your timeline")
                        color: Theme.secondaryText
                        font: Theme.smallFont
                    }
                    Label { text: "›"; color: Theme.secondaryText }
                }
            }
            BusyIndicator {
                anchors.centerIn: parent
                running: folders.loading
                visible: running
            }
            Label {
                textFormat: Text.PlainText
                anchors.centerIn: parent
                width: parent.width - 48
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                visible: !folders.loading && list.count === 0
                color: Theme.secondaryText
                text: folders.error.length > 0 ? folders.error : qsTr("No folders in here.")
            }
        }

        Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Theme.separator }

        RowLayout {
            Layout.fillWidth: true
            Layout.margins: Theme.spacingXl
            spacing: Theme.spacingM
            Label {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                elide: Text.ElideMiddle
                color: Theme.secondaryText
                text: {
                    const target = list.currentIndex >= 0 && list.currentIndex < folders.folders.length
                                       ? folders.folders[list.currentIndex].path : folders.path
                    return qsTr("Into: %1").arg(target)
                }
            }
            Button {
                text: qsTr("Cancel")
                onClicked: picker.reject()
            }
            Button {
                id: chooseButton
                text: picker.acceptText
                highlighted: enabled
                enabled: !folders.loading && !!App.session
                onClicked: {
                    const target = list.currentIndex >= 0 && list.currentIndex < folders.folders.length
                                       ? folders.folders[list.currentIndex].path : folders.path
                    picker.chosen(target)
                    picker.accept()
                }
            }
        }
    }

    Connections {
        target: folders
        function onPathChanged() { list.currentIndex = -1 }
    }
}
