// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// Search results with filter chips (Apple SR-1, SR-2, §16.2): the words typed in the sidebar's field, suggestions
/// (places, people, tags, albums, months and years, kinds, file types), what the words were understood as, the applied
/// chips (removable), the result grid, and "Save as Smart Album" (SR-5).
Page {
    id: page

    readonly property bool isSearchPage: true
    // The page's name for screen readers (MainView names a page by its `title`; this one has none of its own).
    Accessible.name: qsTr("Search")
    property string text
    property alias grid: gridView.grid
    property alias search: searchModel

    background: Rectangle { color: Theme.contentBackground }

    // The applied chips, for the sidebar's search field while it is empty.
    readonly property string chipSummary: searchModel.chips.map(c => c.label).join(" · ")
    onChipSummaryChanged: if (AppWindow.mainView) AppWindow.mainView.setSearchSummary(chipSummary)
    Component.onDestruction: if (AppWindow.mainView) AppWindow.mainView.setSearchSummary("")

    function submit() {
        if (!searchModel.applyUnderstood() && searchModel.suggestions.length > 0 && searchModel.chips.length === 0
                && searchModel.text.trim().length === 0)
            searchModel.addSuggestion(0)
    }

    SearchModel {
        id: searchModel
        session: App.session
        text: page.text
        onTextConsumed: {
            page.text = ""
            if (AppWindow.mainView)
                AppWindow.mainView.setSearchText("")
        }
    }

    MediaModel {
        id: media
        session: App.session
        source: "query"
        key: searchModel.queryKey
    }

    header: PageHeader {
        title: qsTr("Search")
        subtitle: searchModel.hasQuery && media.loaded ? qsTr("%n item(s)", "", media.count) : ""
        HeaderButton {
            text: qsTr("Save as Smart Album…")
            iconId: "add"
            enabled: searchModel.hasQuery
            onClicked: saveDialog.open()
        }
        HeaderButton {
            text: qsTr("Zoom Out")
            iconId: "zoom-out"
            shortcut: "Ctrl+-"
            onClicked: gridView.grid.zoomOut()
        }
        HeaderButton {
            text: qsTr("Zoom In")
            iconId: "zoom-in"
            shortcut: "Ctrl++"
            onClicked: gridView.grid.zoomIn()
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // Applied chips, removable; the result count beside them.
        Flow {
            Layout.fillWidth: true
            Layout.leftMargin: Theme.margin
            Layout.rightMargin: Theme.margin
            Layout.topMargin: visible ? 10 : 0
            visible: searchModel.chips.length > 0
            spacing: Theme.spacingS
            Repeater {
                model: searchModel.chips
                delegate: SearchChip {
                    required property var modelData
                    required property int index
                    text: modelData.label
                    iconId: modelData.icon
                    kindLabel: modelData.kindLabel
                    removable: true
                    onRemoveClicked: searchModel.removeChip(index)
                }
            }
            Button {
                flat: true
                height: 28
                //: Button: removes all search filters
                text: qsTr("Clear")
                onClicked: {
                    searchModel.clear()
                    if (AppWindow.mainView)
                        AppWindow.mainView.setSearchText("")
                }
            }
        }

        // What the words say, as chips: Return or a click applies them.
        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: Theme.margin
            Layout.rightMargin: Theme.margin
            Layout.topMargin: visible ? 10 : 0
            visible: searchModel.understood.length > 0
            spacing: Theme.spacingM
            Label {
                text: qsTr("Search for")
                color: Theme.secondaryText
            }
            Flow {
                Layout.fillWidth: true
                spacing: Theme.spacingS
                Accessible.name: qsTr("Search for %1").arg(searchModel.understood.map(c => c.label).join(", "))
                Repeater {
                    model: searchModel.understood
                    delegate: SearchChip {
                        required property var modelData
                        text: modelData.label
                        iconId: modelData.icon
                        kindLabel: modelData.kindLabel // what the word was understood as (Place, Date, Words…)
                        applied: true
                        onClicked: searchModel.applyUnderstood()
                    }
                }
            }
            Button {
                //: Button: applies the chosen date range to the search
                text: qsTr("Apply")
                highlighted: true
                onClicked: searchModel.applyUnderstood()
            }
        }

        // Suggestions for the typed words.
        Flow {
            Layout.fillWidth: true
            Layout.leftMargin: Theme.margin
            Layout.rightMargin: Theme.margin
            Layout.topMargin: visible ? 10 : 0
            visible: searchModel.suggestions.length > 0
            spacing: Theme.spacingS
            Repeater {
                model: searchModel.suggestions.slice(0, 18)
                delegate: SearchChip {
                    required property var modelData
                    required property int index
                    text: modelData.label
                    iconId: modelData.icon
                    kindLabel: modelData.kindLabel
                    onClicked: searchModel.addSuggestion(index)
                }
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.topMargin: Theme.spacingL
            implicitHeight: 1
            color: Theme.separator
            visible: searchModel.chips.length > 0 || searchModel.suggestions.length > 0 || searchModel.understood.length > 0
        }

        PhotoGridView {
            id: gridView
            Layout.fillWidth: true
            Layout.fillHeight: true
            model: media
            // One grid of the results, newest first: day sections made a section of every hit (smart albums keep them).
            sectionHeaders: false
            emptyTitle: searchModel.hasQuery ? qsTr("No results for “%1”").arg(searchModel.summary) : qsTr("Search your photos")
            emptyText: qsTr("Type places, people, months or years (“March 2024”), “favourites”, “videos” or file types, and pick a suggestion to narrow the search.")
        }
    }

    Dialog {
        id: saveDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: qsTr("Save as Smart Album")
        standardButtons: Dialog.Cancel | Dialog.Ok
        onOpened: { nameField.text = searchModel.suggestedName(); nameField.selectAll(); nameField.forceActiveFocus() }
        ColumnLayout {
            width: 360
            spacing: Theme.spacingM
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("The album keeps this search and shows new photos that match it. It is saved on this computer.")
            }
            TextField {
                id: nameField
                Layout.fillWidth: true
                onAccepted: saveDialog.accept()
            }
        }
        onAccepted: {
            const id = searchModel.saveSmartAlbum(nameField.text)
            if (id.length > 0)
                Notifier.showMessage(qsTr("Saved the smart album “%1”.").arg(nameField.text.trim()))
        }
    }

    Component.onCompleted: {
        gridView.grid.forceActiveFocus()
        if (AppWindow.mainView)
            AppWindow.mainView.setSearchSummary(chipSummary)
    }
}
