// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// Opens links from outside (SPEC §4.8, Apple §4.8): `nextcloudphotos://` links, web links of an account's server and
/// public album links — handed over by a second launch, the command line, the URL scheme or pasted. A link for another
/// signed-in account asks before switching; one for an account that is not signed in here is explained; a public
/// album link shows where it leads before anything loads.
Item {
    id: handler

    /// The route to open once the account asked for is shown.
    property var pendingRoute: null
    /// A photo to open in the viewer once the library has loaded.
    property real pendingPhoto: 0
    property int photoAttempts: 0
    readonly property alias publicLinkDialog: linkDialog

    /// Handles a link; false when it is not one the app opens.
    function open(text) {
        const result = Links.resolve(text, App.accounts, App.session ? App.session.accountId : "")
        if (!result.kind)
            return false
        switch (result.kind) {
        case "public":
            openPublicLink(result.link)
            break
        case "unknown":
            Notifier.showMessage(qsTr("This link is for %1, which is not signed in here.").arg(result.account))
            break
        case "switch":
            switchDialog.route = result.route
            switchDialog.accountIds = result.accountIds
            switchDialog.open()
            break
        case "open":
            if (!App.session)
                Notifier.showMessage(qsTr("Sign in to open this link."))
            else
                openRoute(result.route)
            break
        }
        return true
    }

    /// "Open Public Link…": the dialog, with a link filled in when there is one.
    function openPublicLink(link) {
        linkDialog.link = link || ""
        linkDialog.open()
    }

    function openPublicAlbum(link) {
        const created = publicWindowComponent.createObject(null, { link: link })
        if (created) {
            created.show()
            publicWindows.push(created)
            created.closing.connect(() => {
                publicWindows.splice(publicWindows.indexOf(created), 1)
                created.destroy()
            })
        }
    }
    property var publicWindows: []

    /// Destination names of the Apple app and the web app → the routes of this one (MainView.routes).
    readonly property var destinations: ({ library: "library", photos: "library", albums: "albums", sharedAlbums: "shared",
                                           favorites: "favorites", places: "places", map: "map", archive: "archive", search: "search",
                                           memories: "memories", onThisDay: "memories", people: "people", tags: "tags",
                                           folders: "folders", recent: "recent", trash: "trash", backup: "backup" })

    /// Opens the page of a link's route.
    function openRoute(route) {
        const value = route.value
        switch (route.kind) {
        case "destination": {
            const page = destinations[value]
            if (page === undefined || !AppWindow.mainView || !AppWindow.mainView.hasRoute(page)) {
                // A view this version does not have: said, not answered with another page.
                console.warn("LinkHandler: no page for the destination \"" + value + "\"")
                Notifier.showMessage(qsTr("This link opens a view that this version of the app does not have."))
                return
            }
            Navigator.navigate(page, value === "photos" ? { kind: "photos" } : {})
            return
        }
        case "album":
            Navigator.navigate("album", { albumId: value, title: value.substring(value.indexOf(":") + 1) })
            return
        case "place":
            Navigator.navigate("place", { name: value })
            return
        case "person":
            Navigator.navigate("person", { name: value })
            return
        case "tag":
            Navigator.navigate("tag", { name: value })
            return
        case "folder":
            Navigator.navigate("folder", { path: value })
            return
        case "search":
            Navigator.navigate("search", { text: value })
            return
        case "memory":
            Navigator.navigate("memory", { memoryId: value })
            return
        case "photo":
        case "library": {
            const item = App.session.item(route.fileId)
            // Only what the library shows anyway (Apple DeepLink.mayOpen).
            if (!item.fileId || item.isArchived) {
                Notifier.showMessage(qsTr("This photo is not in your library."))
                Navigator.navigate("library")
                return
            }
            Navigator.navigate("library")
            pendingPhoto = route.fileId
            photoAttempts = 0
            photoTimer.start()
            return
        }
        }
    }

    Timer {
        id: photoTimer
        interval: 200
        repeat: true
        onTriggered: {
            const grid = AppWindow.activeGrid
            handler.photoAttempts++
            if (grid && grid.model && grid.model.loaded) {
                const index = grid.model.indexOf(handler.pendingPhoto)
                if (index >= 0) {
                    stop()
                    grid.ensureVisible(index)
                    Navigator.openViewer(grid.model, index)
                    return
                }
            }
            if (handler.photoAttempts > 40) {
                stop()
                Notifier.showMessage(qsTr("This photo is not in your library."))
            }
        }
    }

    Connections {
        target: App
        function onSessionChanged() {
            if (handler.pendingRoute && App.session) {
                const route = handler.pendingRoute
                handler.pendingRoute = null
                // After the main view of the new account is built.
                Qt.callLater(() => handler.openRoute(route))
            }
        }
    }

    Dialog {
        id: switchDialog
        property var route: ({})
        property var accountIds: []
        readonly property var choices: App.accounts.filter(a => accountIds.indexOf(a.id) >= 0)
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: qsTr("Switch Account?")
        standardButtons: Dialog.Cancel | Dialog.Ok
        ColumnLayout {
            width: 380
            spacing: Theme.spacingL
            Label {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: switchDialog.choices.length === 1
                      ? qsTr("This link is for %1 on %2.").arg(switchDialog.choices[0].displayName).arg(switchDialog.choices[0].host)
                      : qsTr("This link is for another account. Open it in:")
            }
            ComboBox {
                id: accountChoice
                Layout.fillWidth: true
                visible: switchDialog.choices.length > 1
                model: switchDialog.choices.map(a => a.displayName + " – " + a.host)
            }
        }
        Component.onCompleted: {
            const ok = standardButton(Dialog.Ok)
            if (ok)
                //: Button, verb: switch to the other account
                ok.text = qsTr("Switch")
        }
        onAccepted: {
            const choice = choices[choices.length > 1 ? accountChoice.currentIndex : 0]
            if (!choice)
                return
            handler.pendingRoute = route
            App.switchAccount(choice.id)
        }
    }

    OpenPublicLinkDialog {
        id: linkDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        onOpenRequested: link => handler.openPublicAlbum(link)
    }

    Component {
        id: publicWindowComponent
        PublicAlbumWindow {}
    }

    // A link pasted into the window (not into a text field) opens like one handed over.
    Shortcut {
        sequences: [StandardKey.Paste]
        enabled: !AppWindow.viewerActive
        onActivated: {
            const text = Links.clipboardText()
            if (!handler.open(text) && (text.startsWith("nc://login") || text.startsWith("nc://onetime-login")))
                App.loginWithLink(text)
        }
    }
}
