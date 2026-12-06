// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// Compare (Apple §15.2): 2–4 photos side by side (one above the other in a tall window) or 2 × 2. Zoom and pan are
/// shared, relative to "fit": zoom into one and all follow. Z, a click or the toolbar button toggles 100 % of the photo
/// with the focus; arrow keys move the focus; the culling keys rate it; Return ("Keep This One") picks it and rejects
/// the others after a confirmation.
FocusScope {
    id: compare

    /// The photos, in the order shown.
    property var fileIds: []
    property int focusIndex: 0
    property real zoom: 1
    property real centerX: 0.5
    property real centerY: 0.5
    signal closeRequested()

    readonly property int count: media.count
    readonly property bool tall: height > width * 1.1
    readonly property var focusedFileId: media.count > focusIndex ? media.fileIdAt(focusIndex) : 0

    function automation(command) {
        const parts = command.split(" ")
        switch (parts[0]) {
        case "state":
            return JSON.stringify({ count: media.count, focus: focusIndex, fileId: focusedFileId, zoom: zoom })
        case "focus": focusIndex = Math.max(0, Math.min(media.count - 1, parseInt(parts[1]) || 0)); return String(focusIndex)
        case "loupe": toggleFocused(); return String(zoom)
        case "key": AppWindow.cull.actions.key([focusedFileId], parts[1]); return "ok"
        }
        return "unknown"
    }

    function toggleFocused() {
        const cell = panes.itemAt(focusIndex)
        if (cell)
            cell.loupe.toggleAt(cell.width / 2, cell.height / 2)
    }

    MediaModel {
        id: media
        session: App.session
        source: "ids"
        keepOrder: true
        key: compare.fileIds.join(",")
    }

    focus: true
    Component.onCompleted: forceActiveFocus()

    Rectangle { anchors.fill: parent; color: "black" }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 52
            color: Theme.stageBackground
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: Theme.spacingL
                anchors.rightMargin: Theme.spacingL
                spacing: Theme.spacingM
                ViewerButton { iconId: "close"; text: qsTr("Close Compare"); onClicked: compare.closeRequested() }
                Label {
                    Layout.fillWidth: true
                    text: qsTr("Compare %n photo(s)", "", media.count)
                    color: Theme.overlayText
                    font.weight: Font.DemiBold
                }
                ViewerButton {
                    iconId: "zoom-in"
                    text: compare.zoom > 1.01 ? qsTr("Fit (Z)") : qsTr("100 % (Z)")
                    checked: compare.zoom > 1.01
                    onClicked: compare.toggleFocused()
                }
                Button {
                    text: qsTr("Keep This One…")
                    // linux-pass: the suggested action; a plain button is dark on dark in the light looks.
                    highlighted: enabled
                    enabled: media.count > 1
                    onClicked: keepDialog.open()
                }
            }
        }
        GridLayout {
            id: grid
            Layout.fillWidth: true
            Layout.fillHeight: true
            columns: compare.count <= 2 ? (compare.tall ? 1 : 2) : 2
            rowSpacing: 2
            columnSpacing: 2
            Repeater {
                id: panes
                model: media.count
                delegate: Item {
                    id: cell
                    required property int index
                    readonly property alias loupe: paneLoupe
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    CullLoupe {
                        id: paneLoupe
                        anchors.fill: parent
                        model: media
                        index: cell.index
                        zoom: compare.zoom
                        centerX: compare.centerX
                        centerY: compare.centerY
                        highlighted: cell.index === compare.focusIndex && media.count > 1
                        onActivated: compare.focusIndex = cell.index
                        onZoomRequested: (z, x, y) => { compare.zoom = z; compare.centerX = x; compare.centerY = y }
                        onPanRequested: (x, y) => { compare.centerX = x; compare.centerY = y }
                    }
                    CullMarkBadge {
                        anchors.left: parent.left
                        anchors.top: parent.top
                        anchors.margins: Theme.spacingL
                        mark: { void AppWindow.cull.actions.revision; return paneLoupe.fileId ? AppWindow.cull.actions.mark(paneLoupe.fileId) : ({}) }
                        size: 14
                    }
                    Label {
                        textFormat: Text.PlainText
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.margins: Theme.spacingL
                        text: paneLoupe.details.name || ""
                        color: Theme.overlayText
                        padding: Theme.spacingXs
                        background: Rectangle { radius: Theme.badgeRadius; color: Qt.rgba(0, 0, 0, 0.5) }
                    }
                }
            }
        }
    }

    Dialog {
        id: keepDialog
        anchors.centerIn: parent
        modal: true
        title: qsTr("Keep this photo?")
        standardButtons: Dialog.Cancel | Dialog.Ok
        contentWidth: 360 // linux-pass: a wrapped label of fixed width made a binding loop on implicitWidth
        Label {
            textFormat: Text.PlainText
            width: keepDialog.availableWidth
            wrapMode: Text.Wrap
            text: qsTr("The photo with the focus is picked and the other %n photo(s) are rejected.", "", Math.max(0, media.count - 1))
        }
        onAccepted: {
            const marks = []
            for (let i = 0; i < media.count; ++i) {
                const id = media.fileIdAt(i)
                const current = AppWindow.cull.actions.mark(id)
                marks.push({ fileId: id, rating: current.rating, flag: i === compare.focusIndex ? "pick" : "reject" })
            }
            AppWindow.cull.actions.setMarks(marks)
            AppWindow.cull.feedback(qsTr("Kept 1, rejected %n", "", media.count - 1))
        }
        onClosed: compare.forceActiveFocus()
    }

    Keys.onPressed: event => {
        if (AppWindow.cull.actions.isCullingKey(event.text, event.modifiers) && compare.focusedFileId) {
            AppWindow.cull.actions.key([compare.focusedFileId], event.text)
            event.accepted = true
            return
        }
        if (event.modifiers & (Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier))
            return
        const columns = grid.columns
        switch (event.key) {
        case Qt.Key_Left: compare.focusIndex = Math.max(0, compare.focusIndex - 1); break
        case Qt.Key_Right: compare.focusIndex = Math.min(media.count - 1, compare.focusIndex + 1); break
        case Qt.Key_Up: compare.focusIndex = Math.max(0, compare.focusIndex - columns); break
        case Qt.Key_Down: compare.focusIndex = Math.min(media.count - 1, compare.focusIndex + columns); break
        case Qt.Key_Z:
        case Qt.Key_Space: compare.toggleFocused(); break
        case Qt.Key_Return:
        case Qt.Key_Enter: keepDialog.open(); break
        case Qt.Key_Escape:
            if (compare.zoom > 1.01) compare.zoom = 1
            else compare.closeRequested()
            break
        default: return
        }
        event.accepted = true
    }
}
