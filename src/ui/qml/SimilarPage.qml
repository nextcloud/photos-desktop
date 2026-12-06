// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// "Show Similar" (Apple §15.5, SPEC-2026-11-27 §7.1 row §15.5): the photos most alike to one, most alike first, found on this
/// computer with classic fingerprints of the previews. The photo's moment (alike shots minutes apart) gets "Keep Best…".
Page {
    id: page

    property var fileId: 0
    property alias grid: gridView.grid
    readonly property var source: fileId && App.session ? App.session.item(fileId) : ({})

    function automation(command) {
        if (command === "state")
            return JSON.stringify({ fileId: page.fileId, count: search.count, compared: search.compared, total: search.total,
                                    best: search.best, others: search.others, searching: search.searching, key: search.key })
        if (command === "keep-best") { keepDialog.open(); return "opened" }
        return "unknown"
    }

    background: Rectangle { color: Theme.contentBackground }

    SimilarSearch {
        id: search
        session: App.session
        fileId: page.fileId
    }

    MediaModel {
        id: media
        session: App.session
        source: "ids"
        keepOrder: true
        // The photo searched from first, then the others, most alike first.
        key: page.fileId ? [page.fileId].concat(search.key.length > 0 ? search.key.split(",") : []).join(",") : ""
    }

    header: PageHeader {
        title: qsTr("Similar Photos")
        showBack: StackView.view && StackView.view.depth > 1
        onBackClicked: StackView.view.pop()
        subtitle: {
            const parts = []
            if (page.source.name)
                parts.push(qsTr("Like “%1”").arg(page.source.name))
            if (search.total > 0 && !search.searching || search.count > 0)
                parts.push(qsTr("%n similar photo(s)", "", search.count))
            if (search.compared < search.total)
                parts.push(qsTr("compared %1 of %2").arg(search.compared).arg(search.total))
            else if (search.searching && search.count === 0)
                parts.push(qsTr("Comparing…"))
            return parts.join(" · ")
        }
        HeaderButton {
            text: qsTr("Keep Best…")
            iconId: "pick"
            primary: true
            visible: search.best > 0 && search.others.length > 0
            onClicked: keepDialog.open()
        }
        HeaderButton {
            text: qsTr("Compare")
            iconId: "compare"
            enabled: gridView.grid.selectionCount >= 2 && gridView.grid.selectionCount <= 4
            onClicked: AppWindow.cull.openCompare(gridView.grid.selectedFileIds())
        }
    }

    PhotoGridView {
        id: gridView
        anchors.fill: parent
        model: media
        sectionHeaders: false
        emptyTitle: search.searching || search.compared < search.total ? qsTr("Comparing…") : qsTr("No similar photos")
        emptyText: qsTr("Photos are compared on this computer by their layout and colours.")
    }

    Dialog {
        id: keepDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: qsTr("Keep the best shot?")
        standardButtons: Dialog.Cancel | Dialog.Ok
        Label {
            textFormat: Text.PlainText
            width: 380
            wrapMode: Text.Wrap
            text: qsTr("%n other shot(s) of this moment will be deleted.", "", search.others.length) + " "
                  + (App.session && App.session.features.trashbin ? qsTr("Deleted items go to the trash bin, where they can be restored.")
                                                                  : qsTr("Your server has no trash bin; this can't be undone."))
        }
        Component.onCompleted: { const ok = standardButton(Dialog.Ok); if (ok) ok.text = qsTr("Delete Others") }
        onAccepted: {
            App.session.deleteItems(search.others)
            Notifier.showMessage(qsTr("Deleted %n item(s).", "", search.others.length))
        }
    }

    Component.onCompleted: gridView.grid.forceActiveFocus()
}
