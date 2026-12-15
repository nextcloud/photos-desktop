// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// The Upload dialog (SPEC-2026-11-27 §8.4): files from the file manager, "Send to", a drop on the window or `--upload` ask
/// where they go — the account (when there are several), the folder on the server (the folder browser) and an
/// optional album — unless "Upload without asking" is on. One request at a time from `UploadRouter`.
Dialog {
    id: dialog

    property var request: ({})
    readonly property var accounts: App.accounts.filter(a => !a.signedOut)
    property string folder: "/Photos"

    modal: true
    title: qsTr("Upload to Nextcloud")
    anchors.centerIn: parent
    width: Math.min(500, parent ? parent.width - 48 : 500)

    // linux-pass: albums are only synced once the Albums page was shown; the album list was empty before.
    onAboutToShow: if (App.session) App.session.refreshAlbums(false)

    readonly property alias picker: folderPicker
    function openFolderPicker() {
        folderPicker.startPath = dialog.folder
        folderPicker.open()
    }

    /// Shows the next waiting request, if the dialog is free.
    function openNext() {
        if (visible || folderPicker.visible || UploadRouter.pendingCount === 0)
            return
        request = UploadRouter.takeRequest()
        if (!request.paths)
            return
        folder = request.folder
        albumBox.choose(request.albumId, request.albumName)
        withoutAsking.checked = UploadRouter.uploadWithoutAsking
        open()
    }

    onAccepted: {
        UploadRouter.uploadWithoutAsking = withoutAsking.checked
        const newAlbum = albumBox.currentIndex === albumBox.newIndex ? newAlbumName.text.trim() : ""
        const albumId = albumBox.currentIndex > 0 && albumBox.currentIndex < albumBox.newIndex
                            ? albums.get(albumBox.currentIndex - 1).id : ""
        const count = UploadRouter.send(request.paths, folder, albumId, newAlbum)
        if (count > 0)
            Notifier.showMessage(qsTr("Uploading %n item(s)…", "", count), qsTr("Show"),
                                 () => AppWindow.uploadController.showTransfers(null))
    }
    onClosed: {
        folderPicker.close() // linux-pass: the picker stayed on screen when the dialog was closed under it
        Qt.callLater(openNext)
    }

    AlbumModel {
        id: albums
        session: App.session
        kind: "own"
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 14

        // What goes up
        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.spacingXl
            Rectangle {
                implicitWidth: 44
                implicitHeight: 44
                radius: 10
                color: Qt.rgba(Theme.accent.r, Theme.accent.g, Theme.accent.b, 0.14)
                Icon { anchors.centerIn: parent; iconId: "upload"; size: 22; color: Theme.accent }
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2
                Label {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    font.weight: Font.DemiBold
                    elide: Text.ElideRight
                    text: {
                        const p = dialog.request.photos || 0, v = dialog.request.videos || 0
                        if (p > 0 && v > 0)
                            return qsTr("%1 photos and %2 videos").arg(p).arg(v)
                        return v > 0 ? qsTr("%n video(s)", "", v) : qsTr("%n photo(s)", "", p)
                    }
                }
                Label {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    color: Theme.secondaryText
                    font: Theme.smallFont
                    elide: Text.ElideRight
                    text: {
                        const names = dialog.request.names || []
                        const more = (dialog.request.count || 0) - names.length
                        const list = names.join(", ") + (more > 0 ? qsTr(" and %n more", "", more) : "")
                        return App.formatBytes(dialog.request.bytes || 0) + " · " + list
                    }
                }
            }
        }

        GridLayout {
            Layout.fillWidth: true
            columns: 2
            columnSpacing: Theme.spacingXl
            rowSpacing: Theme.spacingL

            // Account (only when there is a choice)
            Label {
                visible: dialog.accounts.length > 1
                text: qsTr("Account")
                color: Theme.secondaryText
            }
            ColumnLayout {
                visible: dialog.accounts.length > 1
                Layout.fillWidth: true
                spacing: 2
                ComboBox {
                    id: accountBox
                    Layout.fillWidth: true
                    model: dialog.accounts
                    textRole: "label"
                    valueRole: "id"
                    displayText: {
                        const a = dialog.accounts.find(x => x.current)
                        return a ? a.displayName + " · " + a.host : ""
                    }
                    delegate: ItemDelegate {
                        required property var modelData
                        width: ListView.view ? ListView.view.width : implicitWidth
                        text: modelData.displayName + " · " + modelData.host
                        highlighted: modelData.current
                    }
                    onActivated: index => {
                        const account = dialog.accounts[index]
                        if (account && !account.current) {
                            // One account is open at a time (SPEC §4.4): the window switches to it.
                            App.switchAccount(account.id)
                            const last = UploadRouter.lastFolder(account.id)
                            dialog.folder = last.length > 0 ? last
                                          : (App.session && App.session.features.uploadFolder) || "/Photos"
                            albumBox.choose("", "")
                        }
                    }
                }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: Theme.secondaryText
                    font: Theme.smallFont
                    text: qsTr("Choosing another account shows it in the window.")
                }
            }

            // Folder
            Label { text: qsTr("Folder"); color: Theme.secondaryText }
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.spacingM
                Icon { iconId: "folder"; size: 18; color: Theme.accent }
                Label {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    text: dialog.folder
                    elide: Text.ElideMiddle
                }
                Button {
                    text: qsTr("Change…")
                    enabled: !!App.session
                    onClicked: dialog.openFolderPicker()
                }
            }

            // Album
            Label { text: qsTr("Album"); color: Theme.secondaryText }
            ComboBox {
                id: albumBox
                Layout.fillWidth: true
                readonly property int newIndex: albums.count + 1
                property string wantedId: ""
                property string wantedName: ""
                model: {
                    //: First entry of the album list: do not add the uploads to an album
                    const list = [qsTr("None")]
                    for (let i = 0; i < albums.count; ++i)
                        list.push(albums.get(i).title)
                    list.push(qsTr("New Album…"))
                    return list
                }
                function choose(albumId, albumName) {
                    wantedId = albumId || ""
                    wantedName = albumName || ""
                    apply()
                }
                function apply() {
                    newAlbumName.text = ""
                    if (wantedId.length > 0 || wantedName.length > 0) {
                        for (let i = 0; i < albums.count; ++i) {
                            const a = albums.get(i)
                            if (a.id === wantedId || (wantedName.length > 0 && a.title.toLowerCase() === wantedName.toLowerCase())) {
                                currentIndex = i + 1
                                return
                            }
                        }
                        if (wantedName.length > 0) {
                            currentIndex = newIndex
                            newAlbumName.text = wantedName
                            return
                        }
                    }
                    currentIndex = 0
                }
                Connections {
                    target: albums
                    function onCountChanged() { if (dialog.visible) albumBox.apply() }
                }
            }
            Item { visible: albumBox.currentIndex === albumBox.newIndex; implicitWidth: 1 }
            TextField {
                id: newAlbumName
                visible: albumBox.currentIndex === albumBox.newIndex
                Layout.fillWidth: true
                placeholderText: qsTr("Album name")
                Accessible.name: placeholderText
            }
        }

        CheckBox {
            id: withoutAsking
            text: qsTr("Upload without asking next time")
        }
        Label {
            Layout.fillWidth: true
            Layout.topMargin: -10
            leftPadding: withoutAsking.indicator ? withoutAsking.indicator.width + withoutAsking.spacing : 0
            wrapMode: Text.Wrap
            color: Theme.secondaryText
            font: Theme.smallFont
            text: qsTr("Files then go straight to this folder. You can change this in Settings › Uploads.")
            visible: withoutAsking.checked
        }
    }

    footer: DialogButtonBox {
        Button {
            text: qsTr("Upload")
            highlighted: enabled
            enabled: !!App.session && (albumBox.currentIndex !== albumBox.newIndex || newAlbumName.text.trim().length > 0)
            DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
        }
        Button {
            text: qsTr("Cancel")
            DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
        }
    }

    CaptureFolderPicker {
        id: folderPicker
        parent: dialog.parent
        acceptText: qsTr("Choose")
        timelineFolders: App.session ? (App.session.features.sourceFolders || []) : []
        onChosen: path => dialog.folder = path
    }
}
