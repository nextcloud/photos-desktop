// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// Utilities › Recently deleted (SPEC §7.14, Apple §7.14): the photos and videos in the trash bin of the account,
/// newest deletion first; restore them, delete them for good, or empty the trash bin. Behind the same authentication as
/// the Archive: nothing is loaded or shown before it.
Page {
    id: page
    readonly property var grid: null
    property var selection: ({})
    readonly property var selectedRows: Object.keys(selection).map(k => parseInt(k)).sort((a, b) => a - b)
    property int anchorRow: -1

    background: Rectangle { color: Theme.contentBackground }

    TrashModel {
        id: trash
        session: AppLock.archiveUnlocked ? App.session : null
        onCountChanged: page.selection = ({})
        onFinished: message => Notifier.showMessage(message)
    }

    function select(row, modifiers) {
        const next = Object.assign({}, selection)
        if (modifiers & Qt.ShiftModifier && anchorRow >= 0) {
            for (let r = Math.min(anchorRow, row); r <= Math.max(anchorRow, row); ++r)
                next[r] = true
        } else if (modifiers & (Qt.ControlModifier | Qt.MetaModifier)) {
            if (next[row]) delete next[row]
            else next[row] = true
            anchorRow = row
        } else {
            for (const k in next) delete next[k]
            next[row] = true
            anchorRow = row
        }
        selection = next
    }

    header: PageHeader {
        title: qsTr("Recently Deleted")
        subtitle: !AppLock.archiveUnlocked ? "" : trash.loading ? qsTr("Loading…")
                                : trash.count > 0 ? qsTr("%n item(s)", "", trash.count) + " · " + App.formatBytes(trash.totalSize) : ""
        HeaderButton {
            text: page.selectedRows.length > 1 ? qsTr("Restore %n Items", "", page.selectedRows.length) : qsTr("Restore")
            iconId: "restore"
            visible: AppLock.archiveUnlocked
            primary: true
            enabled: page.selectedRows.length > 0
            onClicked: trash.restore(page.selectedRows)
        }
        HeaderButton {
            text: qsTr("Delete Permanently…")
            iconId: "trash"
            enabled: page.selectedRows.length > 0
            visible: AppLock.archiveUnlocked
            onClicked: deleteDialog.open()
        }
        HeaderButton {
            id: moreButton
            //: Button that opens a menu with further commands
            text: qsTr("More")
            iconId: "more"
            visible: AppLock.archiveUnlocked
            onClicked: moreMenu.popup(moreButton, 0, moreButton.height)
            Menu {
                id: moreMenu
                MenuItem { text: qsTr("Select All"); enabled: trash.count > 0; onTriggered: page.selectAll() }
                MenuItem { text: qsTr("Reload"); onTriggered: trash.reload() }
                MenuSeparator {}
                MenuItem { text: qsTr("Empty Trash Bin…"); enabled: trash.count > 0; onTriggered: emptyDialog.open() }
            }
        }
    }

    /// Automation (screenshots, smoke tests): "list", "select <row> [row…]", "restore", "delete".
    function automation(command) {
        if (!AppLock.archiveUnlocked)
            return "locked"
        const parts = command.split(" ")
        switch (parts[0]) {
        case "list": {
            const names = []
            for (let r = 0; r < trash.count; ++r)
                names.push(trash.data(trash.index(r, 0), Qt.DisplayRole))
            return JSON.stringify(names)
        }
        case "select": {
            const next = {}
            parts.slice(1).forEach(r => next[parseInt(r)] = true)
            selection = next
            return String(selectedRows.length)
        }
        case "restore": trash.restore(selectedRows); return "restoring"
        case "delete": trash.deletePermanently(selectedRows); return "deleting"
        }
        return "unknown"
    }

    function selectAll() {
        const next = {}
        for (let r = 0; r < trash.count; ++r)
            next[r] = true
        selection = next
    }

    Item {
        anchors.fill: parent
        visible: AppLock.archiveUnlocked

        GridView {
            id: gridView
            anchors.fill: parent
            anchors.margins: Theme.margin
            anchors.rightMargin: Theme.margin - 12
            clip: true
            model: trash
            readonly property int columns: Math.max(2, Math.floor(width / 180))
            cellWidth: Math.floor(width / columns)
            cellHeight: cellWidth + 44
            focus: true
            ScrollBar.vertical: ScrollBar {}
            delegate: SelectableTile {
                required property int index
                required property string name
                required property string location
                required property real deletedAt
                required property bool isVideo
                required property string preview
                width: gridView.cellWidth - 12
                height: gridView.cellHeight - 12
                source: preview
                title: name
                subtitle: qsTr("Deleted %1").arg(App.formatDate(deletedAt)) + (location.length > 0 ? " · " + location : "")
                showsVideo: isVideo
                selected: !!page.selection[index]
                onClicked: modifiers => page.select(index, modifiers)
                onDoubleClicked: { page.select(index, 0); trash.restore([index]) }
            }
            Keys.onPressed: event => {
                if ((event.key === Qt.Key_Delete || event.key === Qt.Key_Backspace) && page.selectedRows.length > 0) {
                    deleteDialog.open()
                    event.accepted = true
                } else if (event.matches(StandardKey.SelectAll)) {
                    page.selectAll()
                    event.accepted = true
                }
            }
        }

        Label {
            anchors.bottom: parent.bottom
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottomMargin: Theme.spacingL
            visible: trash.count > 0
            text: qsTr("Items in the trash bin are deleted for good after a while, as your server is set up.")
            color: Theme.tertiaryText
            font: Theme.smallFont
        }

        ColumnLayout {
            anchors.centerIn: parent
            visible: !trash.loading && trash.count === 0
            width: Math.min(parent.width - 48, 420)
            spacing: Theme.spacingL
            Icon { Layout.alignment: Qt.AlignHCenter; iconId: "trash"; size: 56; color: Theme.tertiaryText }
            Label {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                text: trash.error.length > 0 ? qsTr("Couldn't load the trash bin") : qsTr("No recently deleted items")
                font: Theme.titleFont
                wrapMode: Text.Wrap
            }
            Label {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                color: Theme.secondaryText
                text: trash.error.length > 0 ? trash.error : qsTr("Photos and videos you delete stay in your Nextcloud's trash bin for a while; you can restore them here.")
            }
            Button {
                Layout.alignment: Qt.AlignHCenter
                visible: trash.error.length > 0
                text: qsTr("Try Again")
                onClicked: trash.reload()
            }
        }
        BusyIndicator {
            anchors.centerIn: parent
            running: trash.loading && trash.count === 0
            visible: running
        }
    }

    ProtectedGate {
        anchors.centerIn: parent
        width: Math.min(parent.width - 48, 420)
        heading: qsTr("Recently Deleted is locked")
        systemText: qsTr("Unlock it with %1 to see your recently deleted photos.")
        pinText: qsTr("Enter your app PIN to see your recently deleted photos.")
        setupText: qsTr("Set an app PIN to protect your recently deleted photos on this computer.")
        reason: qsTr("open Recently Deleted")
        pinTitle: qsTr("Open Recently Deleted")
        pinTextInDialog: qsTr("Enter your app PIN to show Recently Deleted.")
    }

    Dialog {
        id: deleteDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: qsTr("Delete %n item(s) permanently?", "", page.selectedRows.length)
        standardButtons: Dialog.Cancel | Dialog.Ok
        Label {
            textFormat: Text.PlainText
            width: 380
            wrapMode: Text.Wrap
            text: qsTr("%1 will be removed from your Nextcloud. This can't be undone.").arg(App.formatBytes(trash.sizeOf(page.selectedRows)))
        }
        Component.onCompleted: { const ok = standardButton(Dialog.Ok); if (ok) ok.text = qsTr("Delete Permanently") }
        onAccepted: trash.deletePermanently(page.selectedRows)
    }
    Dialog {
        id: emptyDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: qsTr("Empty the trash bin?")
        standardButtons: Dialog.Cancel | Dialog.Ok
        Label {
            width: 380
            wrapMode: Text.Wrap
            text: qsTr("Everything in the trash bin of your Nextcloud is deleted for good, also files that are not photos or videos. This can't be undone.")
        }
        Component.onCompleted: { const ok = standardButton(Dialog.Ok); if (ok) ok.text = qsTr("Empty Trash Bin") }
        onAccepted: trash.emptyTrash()
    }
}
