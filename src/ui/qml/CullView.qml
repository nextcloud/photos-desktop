// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtCore
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// The culling view (Apple §16.5.2): one photo large on black with a loupe, the marks as buttons, a filmstrip, and
/// the classic hints of the shot — sharpness (Laplacian variance), exposure and clipping, focus peaking (F), clipping
/// warnings (J), histogram (H). Keys: P X U 0–5 with auto-advance, ← → ↑ ↓ Home End, Z or Space toggles 100 %, Esc leaves
/// 100 %, then the view. Fills the window over everything else.
FocusScope {
    // d8-quality: every button and the filmstrip have keys (arrows, P X U, 0–5, Z, Escape; Apple §15.2), so they stay out
    // of the Tab order on purpose; the accessibility audit takes this as their keyboard way.
    property string a11yKeyboardAlternative: qsTr("Arrow keys, P, X, U, 0–5, Z, Escape")
    id: view

    // linux-pass: a text toggle for the dark tool bar in every look (Breeze's ToolButton ignores the palette and drew
    // dark text on black).
    component ChromeToggle: AbstractButton {
        id: toggle
        checkable: true
        hoverEnabled: true
        implicitWidth: toggleLabel.implicitWidth + 20
        implicitHeight: 30
        contentItem: Label {
            id: toggleLabel
            text: toggle.text
            color: "white"
            font.weight: Font.DemiBold
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }
        background: Rectangle {
            radius: Theme.isGnome ? height / 2 : Theme.radius
            color: toggle.checked ? Qt.rgba(1, 1, 1, toggle.hovered ? 0.32 : 0.26)
                   : toggle.down ? Qt.rgba(1, 1, 1, 0.22) : toggle.hovered ? Qt.rgba(1, 1, 1, 0.14) : "transparent"
        }
    }

    property var model
    property int currentIndex: 0
    signal closeRequested(var fileId)

    readonly property var entry: model && currentIndex >= 0 && currentIndex < model.count ? model.get(currentIndex) : ({})
    readonly property var currentFileId: entry.fileId || 0
    readonly property var details: currentFileId && App.session ? App.session.item(currentFileId) : ({})
    readonly property var mark: (window.cull.actions.revision, currentFileId ? window.cull.actions.mark(currentFileId) : ({}))
    property real zoom: 1
    property real centerX: 0.5
    property real centerY: 0.5

    Settings {
        id: toggles
        category: "culling"
        property bool peaking: false
        property bool clipping: false
        property bool histogram: true
    }

    function go(index) {
        if (!model || model.count === 0)
            return
        currentIndex = Math.max(0, Math.min(model.count - 1, index))
    }
    function cullKey(text) {
        if (!currentFileId || !window.cull.actions.key([currentFileId], text))
            return false
        if (window.cull.actions.autoAdvance)
            advanceTimer.restart()
        return true
    }
    function toggleLoupe() {
        if (zoom > 1.01) {
            zoom = 1
        } else {
            zoom = loupe.loupeZoom
            centerX = 0.5
            centerY = 0.5
        }
    }
    /// For the automation hook.
    function automation(command) {
        const parts = command.split(" ")
        switch (parts[0]) {
        case "state":
            return JSON.stringify({ index: currentIndex, count: model ? model.count : 0, fileId: currentFileId, mark: mark,
                                    zoom: zoom, focus: analysis.focusText, sharpness: analysis.sharpness,
                                    exposure: analysis.exposureText, line: analysis.exposureLine })
        case "key": cullKey(parts[1]); return "ok"
        case "go": go(parseInt(parts[1]) || 0); return String(currentIndex)
        case "loupe": toggleLoupe(); return String(zoom)
        case "peaking": toggles.peaking = parts[1] !== "off"; return String(toggles.peaking)
        case "clipping": toggles.clipping = parts[1] !== "off"; return String(toggles.clipping)
        case "histogram": toggles.histogram = parts[1] !== "off"; return String(toggles.histogram)
        }
        return "unknown"
    }

    onCurrentFileIdChanged: zoom = 1
    focus: true
    Component.onCompleted: forceActiveFocus()

    Timer {
        id: advanceTimer
        interval: 160
        onTriggered: view.go(view.currentIndex + 1)
    }

    CullAnalysis {
        id: analysis
        session: App.session
        fileId: view.currentFileId
    }

    Rectangle { anchors.fill: parent; color: "black" }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // Top bar: close, name, date and time, "12 of 340", the mark, the overlay toggles.
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 52
            color: "#161616"
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 10
                anchors.rightMargin: 10
                spacing: 8
                ViewerButton {
                    iconId: "close"
                    text: qsTr("Close Culling View")
                    onClicked: view.closeRequested(view.currentFileId)
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 0
                    Label {
                        Layout.fillWidth: true
                        text: view.details.name || ""
                        color: "white"
                        font.weight: Font.DemiBold
                        elide: Text.ElideMiddle
                    }
                    Label {
                        Layout.fillWidth: true
                        text: [view.details.timestamp ? App.formatDate(view.details.timestamp, true) : "",
                               view.model ? qsTr("%1 of %2").arg(view.currentIndex + 1).arg(view.model.count) : "",
                               analysis.exposureLine].filter(s => s.length > 0).join("  ·  ")
                        color: Qt.rgba(1, 1, 1, 0.7)
                        font: Theme.smallFont
                        elide: Text.ElideRight
                    }
                }
                CullMarkBadge { mark: view.mark; size: 15 }
                // The hints of the shot.
                Label {
                    visible: analysis.ready
                    text: analysis.focusText
                    color: analysis.focus === "soft" ? "#ff9f0a" : analysis.focus === "sharp" ? "#30d158" : Qt.rgba(1, 1, 1, 0.8)
                    font: Theme.smallFont
                    ToolTip.visible: focusHover.hovered
                    ToolTip.text: qsTr("Sharpness %1 (variance of the Laplacian of the preview)").arg(Math.round(analysis.sharpness))
                    HoverHandler { id: focusHover }
                }
                Label {
                    visible: analysis.ready
                    text: analysis.exposureText
                    color: analysis.exposureWarning ? "#ff9f0a" : Qt.rgba(1, 1, 1, 0.8)
                    font: Theme.smallFont
                }
                ViewerButton {
                    iconId: "zoom-in"
                    text: view.zoom > 1.01 ? qsTr("Fit (Z)") : qsTr("100 % (Z)")
                    checked: view.zoom > 1.01
                    onClicked: view.toggleLoupe()
                }
                ChromeToggle {
                    text: qsTr("Peaking")
                    checkable: true
                    checked: toggles.peaking
                    onToggled: toggles.peaking = checked
                    focusPolicy: Qt.NoFocus
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Focus peaking (F)")
                }
                ChromeToggle {
                    text: qsTr("Clipping")
                    checkable: true
                    checked: toggles.clipping
                    onToggled: toggles.clipping = checked
                    focusPolicy: Qt.NoFocus
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Clipped highlights and shadows (J)")
                }
                ChromeToggle {
                    text: qsTr("Histogram")
                    checkable: true
                    checked: toggles.histogram
                    onToggled: toggles.histogram = checked
                    focusPolicy: Qt.NoFocus
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Histogram (H)")
                }
            }
        }

        CullLoupe {
            id: loupe
            Layout.fillWidth: true
            Layout.fillHeight: true
            model: view.model
            index: view.currentIndex
            zoom: view.zoom
            centerX: view.centerX
            centerY: view.centerY
            analysis: analysis
            showPeaking: toggles.peaking
            showClipping: toggles.clipping
            onZoomRequested: (z, x, y) => { view.zoom = z; view.centerX = x; view.centerY = y }
            onPanRequested: (x, y) => { view.centerX = x; view.centerY = y }

            Rectangle {
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.margins: 14
                width: 268
                height: 122
                radius: 8
                color: Qt.rgba(0, 0, 0, 0.55)
                visible: toggles.histogram && analysis.ready
                CullHistogramItem {
                    anchors.fill: parent
                    anchors.margins: 6
                    analysis: analysis
                }
            }
            Label {
                anchors.left: parent.left
                anchors.bottom: parent.bottom
                anchors.margins: 14
                visible: (toggles.peaking || toggles.clipping) && analysis.ready
                text: [toggles.peaking ? qsTr("Peaking %1 %").arg((analysis.peakingCoverage * 100).toFixed(1)) : "",
                       toggles.clipping ? qsTr("Clipped %1 %").arg((analysis.clippingCoverage * 100).toFixed(1)) : ""]
                      .filter(s => s.length > 0).join("  ·  ")
                color: "white"
                padding: 6
                background: Rectangle { radius: 6; color: Qt.rgba(0, 0, 0, 0.55) }
            }
        }

        // The marks as buttons.
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 50
            color: "#161616"
            RowLayout {
                anchors.centerIn: parent
                spacing: 6
                ViewerButton { iconId: "back"; text: qsTr("Previous"); onClicked: view.go(view.currentIndex - 1) }
                ViewerButton { iconId: "pick"; text: qsTr("Pick (P)"); checked: view.mark.flag === "pick"; onClicked: view.cullKey("p") }
                ViewerButton { iconId: "reject"; text: qsTr("Reject (X)"); checked: view.mark.flag === "reject"; onClicked: view.cullKey("x") }
                ViewerButton { iconId: "undo"; text: qsTr("Unflag (U)"); onClicked: view.cullKey("u") }
                Item { implicitWidth: 10 }
                Repeater {
                    model: 5
                    delegate: AbstractButton {
                        required property int index
                        implicitWidth: 30
                        implicitHeight: 34
                        focusPolicy: Qt.NoFocus
                        hoverEnabled: true
                        text: qsTr("%n Star(s)", "", index + 1)
                        Accessible.name: text
                        contentItem: Label {
                            text: index < (view.mark.rating || 0) ? "★" : "☆"
                            color: index < (view.mark.rating || 0) ? "#ffcc00" : (parent.hovered ? "white" : Qt.rgba(1, 1, 1, 0.6))
                            font.pixelSize: 22
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                        }
                        // A click on the star given takes the rating away, as photo apps do.
                        onClicked: view.cullKey(String(index + 1 === (view.mark.rating || 0) ? 0 : index + 1))
                        ToolTip.visible: hovered
                        ToolTip.text: text
                    }
                }
                Item { implicitWidth: 10 }
                ViewerButton { iconId: "forward"; text: qsTr("Next"); onClicked: view.go(view.currentIndex + 1) }
            }
        }

        // The filmstrip: current photo outlined and centred, marks on each, rejected ones dimmed.
        ListView {
            id: strip
            Layout.fillWidth: true
            Layout.preferredHeight: 84
            orientation: ListView.Horizontal
            model: view.model
            currentIndex: view.currentIndex
            spacing: 4
            leftMargin: 8
            rightMargin: 8
            topMargin: 6
            bottomMargin: 6
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            cacheBuffer: 600
            onCurrentIndexChanged: positionViewAtIndex(currentIndex, ListView.Center)
            onCountChanged: positionViewAtIndex(currentIndex, ListView.Center)
            Component.onCompleted: Qt.callLater(() => strip.positionViewAtIndex(strip.currentIndex, ListView.Center))
            delegate: Item {
                id: thumb
                required property int index
                required property var fileId
                readonly property var mark: (window.cull.actions.revision, window.cull.actions.mark(fileId))
                width: 72
                height: 72
                Image {
                    anchors.fill: parent
                    source: view.model.previewSource(thumb.index, 256)
                    fillMode: Image.PreserveAspectCrop
                    asynchronous: true
                    sourceSize: Qt.size(144, 144)
                    opacity: thumb.mark.flag === "reject" ? 0.4 : 1
                }
                Rectangle {
                    anchors.fill: parent
                    color: "transparent"
                    border.width: thumb.index === view.currentIndex ? 3 : 0
                    border.color: Theme.accent
                }
                CullMarkBadge {
                    anchors.left: parent.left
                    anchors.bottom: parent.bottom
                    anchors.margins: 3
                    mark: thumb.mark
                    size: 9
                }
                MouseArea {
                    anchors.fill: parent
                    onClicked: view.currentIndex = thumb.index
                }
            }
            Rectangle { anchors.fill: parent; z: -1; color: "#101010" }
        }
    }

    Keys.onPressed: event => {
        if (window.cull.actions.isCullingKey(event.text, event.modifiers) && view.cullKey(event.text)) {
            event.accepted = true
            return
        }
        if (event.modifiers & (Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier))
            return
        switch (event.key) {
        case Qt.Key_Left:
        case Qt.Key_Up: view.go(view.currentIndex - 1); break
        case Qt.Key_Right:
        case Qt.Key_Down: view.go(view.currentIndex + 1); break
        case Qt.Key_Home: view.go(0); break
        case Qt.Key_End: view.go(view.model ? view.model.count - 1 : 0); break
        case Qt.Key_Z:
        case Qt.Key_Space: view.toggleLoupe(); break
        case Qt.Key_F: toggles.peaking = !toggles.peaking; break
        case Qt.Key_J: toggles.clipping = !toggles.clipping; break
        case Qt.Key_H: toggles.histogram = !toggles.histogram; break
        case Qt.Key_Escape:
            if (view.zoom > 1.01) view.zoom = 1
            else view.closeRequested(view.currentFileId)
            break
        default: return
        }
        event.accepted = true
    }
}
