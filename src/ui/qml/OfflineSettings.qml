// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// Settings › Storage: offline albums, places and selections (SPEC §7.19) and the desktop client's synced copies
/// (SPEC §5.6).
ColumnLayout {
    id: section
    readonly property var offline: App.session ? App.session.offline : null

    Layout.fillWidth: true
    spacing: Theme.spacingL

    Label {
        Layout.topMargin: Theme.spacingM
        text: qsTr("Available offline")
        font: Theme.sectionFont
    }
    Label {
        textFormat: Text.PlainText
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        text: section.offline && section.offline.fileCount > 0
              ? qsTr("%1 in %n item(s) on this computer.", "", section.offline.fileCount).arg(App.formatBytes(section.offline.totalBytes))
              : qsTr("Make albums, places or selected photos available offline from their menu to keep them on this computer.")
    }
    Label {
        textFormat: Text.PlainText
        Layout.fillWidth: true
        visible: text.length > 0
        wrapMode: Text.Wrap
        color: Theme.secondaryText
        font: Theme.smallFont
        text: section.offline ? section.offline.statusText : ""
    }
    CheckBox {
        text: qsTr("Keep originals")
        checked: section.offline ? section.offline.keepOriginals : true
        onToggled: if (section.offline) section.offline.keepOriginals = checked
    }
    Label {
        Layout.fillWidth: true
        Layout.topMargin: -8
        Layout.leftMargin: 28
        wrapMode: Text.Wrap
        color: Theme.secondaryText
        font: Theme.smallFont
        text: qsTr("When off, photos are kept as large previews (4096 pixels), which take much less space. Videos are always kept in full.")
    }
    Repeater {
        model: section.offline ? section.offline.pins : []
        delegate: RowLayout {
            id: rowDelegate
            required property var modelData
            Layout.fillWidth: true
            spacing: Theme.spacingL
            Icon {
                iconId: rowDelegate.modelData.kind === "album" ? "album" : rowDelegate.modelData.kind === "place" ? "place" : "photo"
                color: Theme.secondaryText
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 0
                Label { textFormat: Text.PlainText; Layout.fillWidth: true; text: rowDelegate.modelData.title; elide: Text.ElideRight }
                Label {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    color: Theme.secondaryText
                    font: Theme.smallFont
                    text: rowDelegate.modelData.kept < rowDelegate.modelData.wanted
                          ? qsTr("%1 of %2 items · %3").arg(rowDelegate.modelData.kept).arg(rowDelegate.modelData.wanted).arg(App.formatBytes(rowDelegate.modelData.bytes))
                          : qsTr("%n item(s)", "", rowDelegate.modelData.wanted) + " · " + App.formatBytes(rowDelegate.modelData.bytes)
                }
            }
            Button {
                text: qsTr("Remove")
                onClicked: section.offline.unpin(rowDelegate.modelData.id)
            }
        }
    }
    RowLayout {
        spacing: Theme.spacingM
        Button {
            text: qsTr("Remove All Offline Files…")
            enabled: !!section.offline && (section.offline.fileCount > 0 || section.offline.pinned.length > 0)
            onClicked: removeAllDialog.open()
        }
        Button {
            text: qsTr("Update Now")
            visible: !!section.offline && section.offline.pinned.length > 0
            enabled: !!section.offline && !section.offline.busy
            onClicked: section.offline.refresh()
        }
    }

    Label {
        Layout.topMargin: Theme.spacingXl
        text: qsTr("Nextcloud desktop client")
        font: Theme.sectionFont
    }
    Label {
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        text: App.session && App.session.desktopClientFolders.length > 0
              ? qsTr("Photos in these synced folders are opened from this computer instead of being downloaded again, when the copy is up to date:")
              : qsTr("No folder of this account is synced by the Nextcloud desktop client on this computer.")
    }
    Repeater {
        model: App.session ? App.session.desktopClientFolders : []
        delegate: Label {
            textFormat: Text.PlainText
            required property string modelData
            Layout.fillWidth: true
            Layout.leftMargin: Theme.spacingXl
            text: modelData
            elide: Text.ElideMiddle
            font: Theme.smallFont
        }
    }
    Label {
        Layout.fillWidth: true
        visible: App.session && App.session.desktopClientFolders.length > 0
        wrapMode: Text.Wrap
        color: Theme.secondaryText
        font: Theme.smallFont
        text: qsTr("Online-only files of the desktop client are not opened, so it never downloads them because of this app.")
    }

    Dialog {
        id: removeAllDialog
        parent: Overlay.overlay // not in the layout
        anchors.centerIn: parent // qmllint disable Quick.layout-positioning
        modal: true
        title: qsTr("Remove all offline files?")
        standardButtons: Dialog.Cancel | Dialog.Ok
        Label {
            width: 360
            wrapMode: Text.Wrap
            text: qsTr("Albums, places and photos you made available offline are only shown with a connection again. Nothing is deleted on your server.")
        }
        Component.onCompleted: {
            const ok = standardButton(Dialog.Ok)
            if (ok)
                ok.text = qsTr("Remove All")
        }
        onAccepted: section.offline.removeAll()
    }
}
