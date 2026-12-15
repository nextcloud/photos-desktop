// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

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
            textFormat: Text.PlainText
            text: toggle.text
            color: Theme.overlayText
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
    readonly property var mark: { void AppWindow.cull.actions.revision; return currentFileId ? AppWindow.cull.actions.mark(currentFileId) : ({}) }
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
        if (!currentFileId || !AppWindow.cull.actions.key([currentFileId], text))
            return false
        if (AppWindow.cull.actions.autoAdvance)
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
                                    zoom: zoom, focus: cullAnalysis.focusText, sharpness: cullAnalysis.sharpness,
                                    exposure: cullAnalysis.exposureText, line: cullAnalysis.exposureLine })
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
        id: cullAnalysis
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
            color: Theme.stageBackground
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: Theme.spacingL
                anchors.rightMargin: Theme.spacingL
                spacing: Theme.spacingM
                ViewerButton {
                    iconId: "close"
                    text: qsTr("Close Culling View")
                    onClicked: view.closeRequested(view.currentFileId)
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 0
                    Label {
                        textFormat: Text.PlainText
                        Layout.fillWidth: true
                        text: view.details.name || ""
                        color: Theme.overlayText
                        font.weight: Font.DemiBold
                        elide: Text.ElideMiddle
                    }
                    Label {
                        textFormat: Text.PlainText
                        Layout.fillWidth: true
                        text: [view.details.timestamp ? App.formatDate(view.details.timestamp, true) : "",
                               view.model ? qsTr("%1 of %2").arg(view.currentIndex + 1).arg(view.model.count) : "",
                               cullAnalysis.exposureLine].filter(s => s.length > 0).join("  ·  ")
                        color: Theme.overlayTextTertiary
                        font: Theme.smallFont
                        elide: Text.ElideRight
                    }
                }
                CullMarkBadge { mark: view.mark; size: 15 }
                // The hints of the shot.
                Label {
                    textFormat: Text.PlainText
                    visible: cullAnalysis.ready
                    text: cullAnalysis.focusText
                    color: cullAnalysis.focus === "soft" ? "#ff9f0a" : cullAnalysis.focus === "sharp" ? "#30d158" : Theme.overlayTextSecondary
                    font: Theme.smallFont
                    ToolTip.visible: focusHover.hovered
                    ToolTip.text: qsTr("Sharpness %1 (variance of the Laplacian of the preview)").arg(Math.round(cullAnalysis.sharpness))
                    HoverHandler { id: focusHover }
                }
                Label {
                    textFormat: Text.PlainText
                    visible: cullAnalysis.ready
                    text: cullAnalysis.exposureText
                    color: cullAnalysis.exposureWarning ? "#ff9f0a" : Theme.overlayTextSecondary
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
            analysis: cullAnalysis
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
                color: Theme.badgeBackground
                visible: toggles.histogram && cullAnalysis.ready
                CullHistogramItem {
                    anchors.fill: parent
                    anchors.margins: Theme.spacingS
                    analysis: cullAnalysis
                }
            }
            Label {
                textFormat: Text.PlainText
                anchors.left: parent.left
                anchors.bottom: parent.bottom
                anchors.margins: 14
                visible: (toggles.peaking || toggles.clipping) && cullAnalysis.ready
                text: [toggles.peaking ? qsTr("Peaking %1 %").arg((cullAnalysis.peakingCoverage * 100).toLocaleString(Qt.locale(), "f", 1)) : "",
                       toggles.clipping ? qsTr("Clipped %1 %").arg((cullAnalysis.clippingCoverage * 100).toLocaleString(Qt.locale(), "f", 1)) : ""]
                      .filter(s => s.length > 0).join("  ·  ")
                color: Theme.overlayText
                padding: Theme.spacingS
                background: Rectangle { radius: 6; color: Theme.badgeBackground }
            }
        }

        // The marks as buttons.
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 50
            color: Theme.stageBackground
            RowLayout {
                anchors.centerIn: parent
                spacing: Theme.spacingS
                ViewerButton { iconId: "back"; text: qsTr("Previous"); onClicked: view.go(view.currentIndex - 1) }
                ViewerButton { iconId: "pick"; text: qsTr("Pick (P)"); checked: view.mark.flag === "pick"; onClicked: view.cullKey("p") }
                ViewerButton { iconId: "reject"; text: qsTr("Reject (X)"); checked: view.mark.flag === "reject"; onClicked: view.cullKey("x") }
                ViewerButton { iconId: "undo"; text: qsTr("Unflag (U)"); onClicked: view.cullKey("u") }
                Item { implicitWidth: 10 }
                Repeater {
                    model: 5
                    delegate: AbstractButton {
                        id: abstractButtonDelegate
                        required property int index
                        implicitWidth: 30
                        implicitHeight: 34
                        focusPolicy: Qt.NoFocus
                        hoverEnabled: true
                        text: qsTr("%n Star(s)", "", index + 1)
                        Accessible.name: text
                        contentItem: Label {
                            text: abstractButtonDelegate.index < (view.mark.rating || 0) ? "★" : "☆"
                            color: abstractButtonDelegate.index < (view.mark.rating || 0) ? Theme.overlayStar : (parent.hovered ? Theme.overlayText : Qt.rgba(1, 1, 1, 0.6))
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

        // The filmstrip: current photo outlined and centred, marks on each, rejected ones dimmed (shared with the viewer).
        Filmstrip {
            id: strip
            Layout.fillWidth: true
            Layout.preferredHeight: 84
            model: view.model
            current: view.currentIndex
            onActivated: index => view.currentIndex = index
        }
    }

    Keys.onPressed: event => {
        if (AppWindow.cull.actions.isCullingKey(event.text, event.modifiers) && view.cullKey(event.text)) {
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
