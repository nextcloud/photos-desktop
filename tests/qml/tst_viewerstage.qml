// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// ViewerStage, the photo stage the four viewers share: how a photo is fitted, the zoom limits and what a zoom keeps in
// place, paging by keys, wheel and the side arrows, the controls' timer and what holds them, and its buttons by
// keyboard. No pictures are loaded (the stage lays out by `naturalSize`). Ends with a check for QML warnings.

import QtQuick
import QtQuick.Controls
import QtTest
import Nextcloud.Photos
import Nextcloud.Photos.Tests

Item {
    id: root
    width: 800
    height: 600

    Component {
        id: viewerComponent
        // As a viewer uses the stage: it owns the focus and the keys, and passes them on.
        FocusScope {
            id: holder
            property alias stage: theStage
            property alias first: firstButton
            property alias second: secondButton
            property int clicks: 0
            property var ownKeys: []
            anchors.fill: parent
            focus: true
            Keys.onPressed: event => {
                if (!theStage.handleKey(event))
                    ownKeys.push(event.key)
            }
            ViewerStage {
                id: theStage
                anchors.fill: parent
                naturalSize: Qt.size(1600, 800)
                chromeTimeout: 60
                topBar: [
                    StageButton { id: firstButton; text: "Back"; iconId: "back"; onClicked: ++holder.clicks },
                    Item { Layout.fillWidth: true },
                    StageButton { id: secondButton; text: "Info"; iconId: "info" }
                ]
            }
        }
    }

    SignalSpy { id: nextSpy; signalName: "next" }
    SignalSpy { id: previousSpy; signalName: "previous" }

    TestCase {
        name: "ViewerStage"
        when: windowShown

        function make(properties) {
            const holder = createTemporaryObject(viewerComponent, root)
            verify(holder, "the stage could not be created")
            for (const name in properties || {})
                holder.stage[name] = properties[name]
            holder.forceActiveFocus()
            nextSpy.target = holder.stage
            previousSpy.target = holder.stage
            nextSpy.clear()
            previousSpy.clear()
            return holder
        }

        function test_fit() {
            const stage = make().stage
            // 1600 × 800 in 800 × 600: as wide as the stage, centred.
            compare(stage.photoWidth, 800)
            compare(stage.photoHeight, 400)
            compare(stage.fitScale, 0.5)
            compare(stage.automationState().photo, [0, 100, 800, 400])
            // A small photo fills the stage, unless the viewer shows it at its own size at most.
            stage.naturalSize = Qt.size(200, 100)
            compare(stage.photoWidth, 800)
            stage.upscale = false
            compare(stage.photoWidth, 200)
            compare(stage.automationState().photo, [300, 250, 200, 100])
            // Turned by a quarter: the sides swap.
            stage.upscale = true
            stage.naturalSize = Qt.size(1600, 800)
            stage.quarterTurns = 1
            compare(stage.photoWidth, 300)
            compare(stage.photoHeight, 600)
            stage.quarterTurns = 2
            compare(stage.photoWidth, 800)
        }

        function test_zoomLimits() {
            const stage = make().stage
            compare(stage.zoom, 1)
            compare(stage.maximumZoom, 16)
            stage.zoomTo(100)
            compare(stage.zoom, 16)
            stage.zoomIn()
            compare(stage.zoom, 16)
            stage.zoomTo(0.1)
            compare(stage.zoom, 1)
            stage.zoomOut()
            compare(stage.zoom, 1)
            stage.zoomIn()
            compare(stage.zoom, 1.25)
            stage.zoomOut()
            compare(stage.zoom, 1)
            // A double click: in, and back.
            stage.toggleZoom()
            compare(stage.zoom, 2.5)
            stage.toggleZoom()
            compare(stage.zoom, 1)
            // 100 %: one pixel of the photo on one pixel of the screen.
            stage.zoomToActualSize()
            fuzzyCompare(stage.photoWidth * Screen.devicePixelRatio, 1600, 0.01)
            // … never smaller than fitted (a photo smaller than the stage).
            stage.naturalSize = Qt.size(200, 100)
            stage.zoomToActualSize()
            compare(stage.zoom, 1)
            // The automation command answers with the state.
            compare(JSON.parse(stage.automation("zoom 100")).zoom, 16)
            compare(JSON.parse(stage.automation("fit")).zoom, 1)
            compare(stage.automation("nonsense"), "unknown stage command")
        }

        function test_zoomKeepsThePoint() {
            const stage = make().stage
            // Without a point: the centre stays (the photo is 1600 × 800 at zoom 2, the stage shows its middle).
            stage.zoomTo(2)
            compare(stage.automationState().photo, [-400, -100, 1600, 800])
            stage.zoomToFit()
            compare(stage.automationState().photo, [0, 100, 800, 400])
            // With a point: what is under it stays under it (the photo's top-left corner here).
            stage.zoomTo(2, Qt.point(0, 100))
            compare(stage.automationState().photo, [0, 0, 1600, 800])
            // A new item is shown fitted.
            stage.itemKey = "another"
            compare(stage.zoom, 1)
            compare(stage.automationState().photo, [0, 100, 800, 400])
        }

        function test_paging() {
            const holder = make()
            const stage = holder.stage
            // Nothing before or after: no signal.
            keyClick(Qt.Key_Right)
            keyClick(Qt.Key_Left)
            mouseWheel(stage, 400, 300, 0, -120)
            compare(nextSpy.count, 0)
            compare(previousSpy.count, 0)
            stage.canGoNext = true
            stage.canGoPrevious = true
            keyClick(Qt.Key_Right)
            compare(nextSpy.count, 1)
            keyClick(Qt.Key_Left)
            compare(previousSpy.count, 1)
            mouseWheel(stage, 400, 300, 0, -120)
            compare(nextSpy.count, 2)
            mouseWheel(stage, 400, 300, 0, 120)
            compare(previousSpy.count, 2)
            // Zoomed in, the wheel pans; Ctrl+wheel zooms.
            stage.zoomTo(2)
            mouseWheel(stage, 400, 300, 0, -120)
            compare(nextSpy.count, 2)
            stage.zoomToFit()
            mouseWheel(stage, 400, 300, 0, 120, Qt.NoButton, Qt.ControlModifier)
            compare(stage.zoom, 1.15)
            compare(nextSpy.count, 2)
            compare(previousSpy.count, 2)
        }

        function test_keys() {
            const holder = make()
            const stage = holder.stage
            keyClick(Qt.Key_Plus)
            compare(stage.zoom, 1.25)
            keyClick(Qt.Key_Minus)
            compare(stage.zoom, 1)
            keyClick(Qt.Key_Plus)
            keyClick(Qt.Key_0)
            compare(stage.zoom, 1)
            // Escape is the stage's only while zoomed in; Space only on a video. Otherwise they are the viewer's.
            keyClick(Qt.Key_Plus)
            keyClick(Qt.Key_Escape)
            compare(stage.zoom, 1)
            compare(holder.ownKeys, [])
            keyClick(Qt.Key_Escape)
            keyClick(Qt.Key_Space)
            keyClick(Qt.Key_I)
            compare(holder.ownKeys, [Qt.Key_Escape, Qt.Key_Space, Qt.Key_I])
        }

        function test_chromeTimer() {
            const holder = make()
            const stage = holder.stage
            verify(stage.chromeVisible)
            tryCompare(stage, "chromeVisible", false, 2000)
            // Any key brings the controls back, also one that does nothing else; a modifier alone does not.
            keyClick(Qt.Key_Shift)
            verify(!stage.chromeVisible)
            keyClick(Qt.Key_F7)
            verify(stage.chromeVisible)
            tryCompare(stage, "chromeVisible", false, 2000)
            // A pointer move too.
            mouseMove(stage, 300, 300)
            mouseMove(stage, 320, 310)
            verify(stage.chromeVisible)
            tryCompare(stage, "chromeVisible", false, 2000)
            // The viewer holds them (a menu is open): they stay, and go when it lets go.
            stage.holdChrome = true
            stage.showChrome()
            wait(250)
            verify(stage.chromeVisible)
            stage.holdChrome = false
            tryCompare(stage, "chromeVisible", false, 2000)
            // A paused video keeps them.
            stage.isVideo = true
            stage.showChrome()
            wait(250)
            verify(stage.chromeVisible)
            stage.isVideo = false
            tryCompare(stage, "chromeVisible", false, 2000)
        }

        function test_clicks() {
            const holder = make({ chromeTimeout: 60000 })
            const stage = holder.stage
            // A click on the photo hides the controls (with a mouse; the pointer's next move brings them back).
            mouseClick(stage, 400, 300)
            verify(!stage.chromeVisible)
            mouseMove(stage, 420, 330)
            verify(stage.chromeVisible)
            wait(400) // the next click is not the second of a double click
            // A click on one of the buttons is the button's alone: the controls stay, the focus stays with the viewer.
            mouseClick(holder.first)
            compare(holder.clicks, 1)
            verify(stage.chromeVisible)
            verify(!holder.first.activeFocus)
            verify(holder.activeFocus)
            compare(stage.zoom, 1)
            // (A double click calls toggleZoom(), see test_zoomLimits: Qt Quick Test's clicks are spaced so that two of
            // them never make a double click for a TapHandler.)
        }

        function test_buttonsByKeyboard() {
            const holder = make()
            const stage = holder.stage
            compare(holder.first.focusPolicy, Qt.TabFocus)
            compare(holder.first.Accessible.name, "Back")
            verify(!stage.chromeFocused)
            // Tabbed to (the test moves the focus as Tab does): the controls stay while a button has the focus.
            holder.first.forceActiveFocus(Qt.TabFocusReason)
            verify(holder.first.activeFocus)
            verify(holder.first.visualFocus)
            verify(stage.chromeFocused)
            wait(250)
            verify(stage.chromeVisible)
            // Return presses it, as Space does.
            keyClick(Qt.Key_Return)
            compare(holder.clicks, 1)
            keyClick(Qt.Key_Space)
            compare(holder.clicks, 2)
            // The arrows and the zoom keys still reach the stage.
            stage.canGoNext = true
            keyClick(Qt.Key_Right)
            compare(nextSpy.count, 1)
            keyClick(Qt.Key_Plus)
            compare(stage.zoom, 1.25)
            verify(holder.first.activeFocus)
            // Back with the viewer, the controls go again.
            holder.forceActiveFocus()
            holder.first.focus = false
            verify(!stage.chromeFocused)
            tryCompare(stage, "chromeVisible", false, 2000)
            // The Tab key brings them back and goes to the first button, the next Tab to the second; the viewer does
            // not take the key.
            tryVerify(() => !holder.first.visible, 2000) // faded out
            keyClick(Qt.Key_Tab)
            verify(stage.chromeVisible)
            verify(holder.first.activeFocus)
            keyClick(Qt.Key_Tab)
            verify(holder.second.activeFocus)
            verify(stage.chromeFocused)
        }

        function test_zz_noWarnings() {
            compare(TestSetup.warnings, [])
        }
    }
}
