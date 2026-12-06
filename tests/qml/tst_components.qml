// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The shared components that stand alone, each instantiated outside the main window: their basic properties, the
// names a screen reader gets (Accessible.name), their signals. No account is open. Ends with a check that creating
// and using them produced no QML warning.

import QtQuick
import QtQuick.Controls
import QtTest
import Nextcloud.Photos
import Nextcloud.Photos.Tests

Item {
    id: root
    width: 800
    height: 600

    Component { id: pageHeader; PageHeader { width: 600; title: "Favorites"; subtitle: "12 items" } }
    Component { id: headerButton; HeaderButton { text: "Share"; iconId: "share" } }
    Component {
        id: labelledButtons
        Row {
            readonly property bool showLabels: true
            property alias first: firstButton
            property alias second: secondButton
            HeaderButton { id: firstButton; text: "Remove from Favorites"; iconId: "favorite" }
            HeaderButton { id: secondButton; text: "Zoom In"; iconId: "zoom-in" }
        }
    }
    Component { id: selectableTile; SelectableTile { width: 160; height: 160; title: "Lisbon"; subtitle: "14 photos" } }
    Component { id: albumCard; AlbumCard { width: 200; cardTitle: "Rome 2021"; cardSubtitle: "40 items" } }
    Component { id: memoryCard; MemoryCard { width: 240; height: 160; cardTitle: "On this day"; cardSubtitle: "2019" } }
    Component { id: sidebarRow; SidebarRow { width: 220; text: "Favorites"; iconId: "favorite"; count: "60" } }
    Component { id: searchChip; SearchChip { text: "Lisbon"; kindLabel: "Place" } }
    Component { id: icon; Icon { iconId: "album"; size: 24 } }
    Component { id: viewerButton; ViewerButton { text: "Close"; iconId: "close" } }
    Component { id: messageBanner; MessageBanner {} }
    Component { id: sliderModel; QtObject {
        property int revision: 0
        property var values: ({ exposure: 0.25 })
        function value(name) { return values[name] !== undefined ? values[name] : 0 }
        function setValue(name, v) { values[name] = v; revision++ }
        function reset(name) { values[name] = 0; revision++ }
        function isSet(name) { return values[name] !== undefined }
    } }
    Component { id: editorSlider; EditorSlider { width: 280; name: "exposure"; label: "Exposure" } }

    // A white label on white, scrolled out of a clipping view: not drawn, so not a contrast finding.
    Component {
        id: clippedText
        Item {
            width: 100; height: 40; clip: true
            Rectangle { anchors.fill: parent; color: "white" }
            Label { x: 300; y: 10; text: "Out of sight"; color: "white" }
        }
    }

    SignalSpy { id: spy }

    TestCase {
        name: "Components"
        when: windowShown

        function make(component, properties) {
            const object = createTemporaryObject(component, root, properties || {})
            verify(object, "the component could not be created")
            return object
        }

        function test_pageHeader() {
            const header = make(pageHeader)
            compare(header.title, "Favorites")
            compare(header.shownTitle, "Favorites")
            compare(header.shownSubtitle, "12 items")
            // Outside the main window: no selection, no sidebar to make room for.
            verify(!header.inMainWindow)
            verify(!header.selecting)
            verify(header.height > 0)
        }

        function test_headerButton() {
            const button = make(headerButton)
            compare(button.Accessible.name, "Share")
            verify(button.implicitWidth > 0 && button.implicitHeight > 0)
            spy.clear()
            spy.target = button
            spy.signalName = "clicked"
            mouseClick(button)
            compare(spy.count, 1)
            button.text = "Send"
            compare(button.Accessible.name, "Send")
        }

        // Windows and KDE label a header's buttons while they fit: the width PageHeader adds up is the width the
        // labelled button really has (run with NCP_LOOK=kde by test_qml_components_kde; other looks never label).
        function test_headerButtonLabelWidthIsTheLabelledWidth() {
            if (!Theme.isWindows && !Theme.isKde)
                skip("this look does not label header buttons")
            const row = make(labelledButtons)
            for (const button of [row.first, row.second]) {
                verify(button.labelled)
                compare(button.display, AbstractButton.TextBesideIcon)
                compare(button.labelWidth, Math.ceil(button.implicitWidth), button.text)
            }
        }

        function test_selectableTile() {
            const tile = make(selectableTile)
            compare(tile.Accessible.name, "Lisbon, 14 photos")
            compare(tile.Accessible.role, Accessible.CheckBox)
            compare(tile.Accessible.checked, false)
            tile.selected = true
            compare(tile.Accessible.checked, true)
            tile.subtitle = ""
            compare(tile.Accessible.name, "Lisbon")
            spy.clear()
            spy.target = tile
            spy.signalName = "clicked"
            mouseClick(tile)
            compare(spy.count, 1)
        }

        function test_albumCard() {
            const card = make(albumCard)
            compare(card.Accessible.name, "Rome 2021, 40 items")
            card.cardSubtitle = ""
            compare(card.Accessible.name, "Rome 2021")
            verify(card.implicitHeight > 0)
        }

        function test_memoryCard() {
            const card = make(memoryCard)
            compare(card.Accessible.name, "On this day, 2019")
        }

        /// The audit's contrast findings in this window (AccessibilityAudit, as `a11y-audit` runs it).
        function contrastFindings() {
            return JSON.parse(AccessibilityAudit.run(root.Window.window, "", false)).contrast
        }

        // The card's white text keeps 4.5:1 without a cover (while it loads, or a memory that has none), at every
        // size the strip and the Memories page give it.
        function test_memoryCardTextContrastWithoutCover() {
            const sizes = [[240, 160], [200, 120], [320, 220], [160, 100]]
            for (const size of sizes) {
                const card = make(memoryCard, { width: size[0], height: size[1] })
                waitForRendering(card)
                compare(contrastFindings(), 0, "a card of " + size[0] + "×" + size[1])
                card.destroy()
                wait(0)
            }
        }

        function test_clippedTextIsNotAContrastFinding() {
            const item = make(clippedText)
            waitForRendering(item)
            compare(contrastFindings(), 0)
        }

        function test_sidebarRow() {
            const row = make(sidebarRow)
            compare(row.Accessible.name, "Favorites, 60")
            compare(row.Accessible.role, Accessible.ListItem)
            compare(row.Accessible.selected, false)
            row.selected = true
            compare(row.Accessible.selected, true)
            row.count = ""
            compare(row.Accessible.name, "Favorites")
            spy.clear()
            spy.target = row
            spy.signalName = "clicked"
            mouseClick(row)
            compare(spy.count, 1)
        }

        function test_searchChip() {
            const chip = make(searchChip)
            compare(chip.Accessible.name, "Lisbon, Place")
            compare(chip.applied, false)
            chip.removable = true
            compare(chip.applied, true)
            chip.kindLabel = ""
            compare(chip.Accessible.name, "Lisbon")
        }

        function test_icon() {
            const image = make(icon)
            compare(image.sourceSize.width, 24)
            verify(String(image.source).length > 0)
            // An arrow that points back is mirrored in right-to-left layouts; a picture of a thing is not.
            verify(!image.mirrorInRtl)
            image.iconId = "back"
            verify(image.mirrorInRtl)
        }

        function test_viewerButton() {
            const button = make(viewerButton)
            compare(button.Accessible.name, "Close")
        }

        function test_messageBanner() {
            const banner = make(messageBanner)
            verify(banner)
        }

        function test_editorSlider() {
            const model = make(sliderModel)
            const slider = make(editorSlider, { model: model })
            compare(slider.label, "Exposure")
            fuzzyCompare(slider.current, 0.25, 0.0001)
            model.setValue("exposure", -0.5)
            fuzzyCompare(slider.current, -0.5, 0.0001)
        }

        // Runs last (Qt Quick Test runs the functions in alphabetical order).
        function test_zz_noQmlWarnings() {
            compare(TestSetup.warnings.join("\n"), "")
        }
    }
}
