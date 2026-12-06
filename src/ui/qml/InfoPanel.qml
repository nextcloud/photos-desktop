// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// The info panel (Apple §7.4): caption, rating and flag, date, place with a small map, file, size, dimensions, camera
/// and exposure, owner, and the albums, people and tags the photo is in (each opens its page). Date and place of an own
/// photo can be changed from here.
Pane {
    id: panel
    property var details: ({})
    /// A `PhotoFacts` of the photo shown: camera, albums, people, tags.
    property var facts: null
    /// linux-polish: in a frameless GNOME window the panel's header holds the window buttons (the window's top-right
    /// corner); then the panel has no close button of its own (the viewer's Info button and I close it, as in GNOME's
    /// image viewer), so there are never two × side by side.
    property bool windowControls: false
    signal closeRequested()
    /// "album" {albumId, title}, "place" {name}, "person" {name, isNamed}, "tag" {tagId, name}.
    signal navigateRequested(string target, var args)
    signal adjustDateRequested()
    signal adjustLocationRequested()

    readonly property var fileId: details.fileId || 0
    readonly property bool hasLocation: details.latitude !== undefined && details.longitude !== undefined
    readonly property bool canEdit: !!details.isOwn
    readonly property var cullActions: AppWindow.cull ? AppWindow.cull.actions : null
    readonly property var mark: {
        if (!(cullActions && fileId))
            return {}
        void cullActions.revision
        return cullActions.mark(fileId)
    }

    /// "UTC+2", "UTC−3:30", "UTC" for a UTC offset in seconds.
    function utcText(seconds) {
        if (!seconds)
            return qsTr("UTC")
        const sign = seconds > 0 ? "+" : "−"
        const minutes = Math.round(Math.abs(seconds) / 60)
        const h = Math.floor(minutes / 60)
        const m = minutes % 60
        //: A UTC offset: %1 the sign, %2 hours and minutes ("UTC+2", "UTC−3:30").
        return qsTr("UTC%1%2").arg(sign).arg(h + (m > 0 ? ":" + (m < 10 ? "0" : "") + m : ""))
    }
    /// The capture's own zone, when it is not this computer's at that moment: "11:00 local time (UTC+2)".
    function zoneText() {
        if (!details.capturedAt || details.captureOffset === undefined || !details.timestamp)
            return ""
        const localOffset = -new Date(details.timestamp * 1000).getTimezoneOffset() * 60
        if (localOffset === details.captureOffset)
            return ""
        const there = new Date((details.timestamp + details.captureOffset) * 1000)
        const time = Qt.formatTime(new Date(2000, 0, 1, there.getUTCHours(), there.getUTCMinutes()), Locale.ShortFormat)
        return qsTr("%1 local time (%2)").arg(time).arg(utcText(details.captureOffset))
    }

    padding: 0
    background: Rectangle {
        color: Theme.palette.window
        Rectangle { width: 1; height: parent.height; color: Theme.separator }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.leftMargin: 1
        spacing: 0

        // Header: the title, then the window buttons (GNOME, frameless) or a close button.
        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: panel.windowControls ? 64 : 52
            CsdDragArea { anchors.fill: parent }
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: Theme.margin
                anchors.rightMargin: panel.windowControls ? 12 : Theme.margin - 6
                spacing: Theme.spacingS
                Label {
                    Layout.fillWidth: true
                    text: qsTr("Info")
                    font: Theme.titleFont
                    elide: Text.ElideRight
                }
                IconToolButton {
                    visible: !panel.windowControls
                    iconId: "close"
                    display: AbstractButton.IconOnly
                    text: qsTr("Close Info") // d8-quality: the name screen readers say
                    onClicked: panel.closeRequested()
                    ToolTip.visible: hovered || visualFocus
                    ToolTip.text: text
                }
                CsdWindowControls {
                    visible: panel.windowControls
                    buttons: Csd.endButtons
                }
            }
        }

        ScrollView {
            id: scroll
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentWidth: availableWidth
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

            ColumnLayout {
                id: content
                width: scroll.availableWidth - 2 * Theme.margin
                x: Theme.margin
                spacing: 14

                Item { implicitHeight: 2 }

                Label {
                    Layout.fillWidth: true
                    visible: (panel.details.caption || "").length > 0
                    text: panel.details.caption || ""
                    textFormat: Text.PlainText
                    wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                    font.italic: true
                }

                // Rating and flag (Apple §15.2): a click on the stars rates, on the given star takes the rating away.
                RowLayout {
                    Layout.fillWidth: true
                    visible: !!panel.cullActions && !!panel.fileId
                    spacing: 2
                    Repeater {
                        model: 5
                        delegate: AbstractButton {
                            id: star
                            required property int index
                            readonly property bool filled: index < (panel.mark.rating || 0)
                            implicitWidth: 26
                            implicitHeight: 28
                            hoverEnabled: true
                            text: qsTr("%n Star(s)", "", index + 1)
                            Accessible.name: text
                            contentItem: Label {
                                text: star.filled ? "★" : "☆"
                                color: star.filled ? Theme.star
                                                   : (star.hovered ? Theme.text : Theme.tertiaryText)
                                font.pixelSize: 20
                                horizontalAlignment: Text.AlignHCenter
                                verticalAlignment: Text.AlignVCenter
                            }
                            background: Item {}
                            onClicked: panel.cullActions.rate([panel.fileId], index + 1 === (panel.mark.rating || 0) ? 0 : index + 1)
                            ToolTip.visible: hovered
                            ToolTip.delay: 600
                            ToolTip.text: text
                        }
                    }
                    Item { Layout.fillWidth: true }
                    FlagButton {
                        iconId: "pick"
                        //: Button, verb, culling photos: mark this photo as one to keep
                        text: qsTr("Pick")
                        checked: panel.mark.flag === "pick"
                        tint: "#2ec27e"
                        onClicked: panel.cullActions.flag([panel.fileId], checked ? "none" : "pick")
                    }
                    FlagButton {
                        iconId: "reject"
                        //: Button, verb, culling photos: mark this photo as one to throw out
                        text: qsTr("Reject")
                        checked: panel.mark.flag === "reject"
                        tint: Theme.dangerFill
                        onClicked: panel.cullActions.flag([panel.fileId], checked ? "none" : "reject")
                    }
                }

                InfoRow {
                    iconId: "memories"
                    title: panel.details.timestamp ? App.formatDate(panel.details.timestamp, true) : ""
                    subtitle: panel.details.capturedAt ? panel.zoneText() : qsTr("Date of the file (no capture date)")
                    actions: panel.canEdit ? [{ text: qsTr("Adjust Date…"), run: () => panel.adjustDateRequested() }] : []
                }

                // The place: its name opens the Places page of that place; a small map below with a pin.
                InfoRow {
                    iconId: "place"
                    visible: panel.hasLocation || (panel.details.place || "").length > 0
                    title: panel.details.place || qsTr("Location")
                    titleLink: (panel.details.place || "").length > 0
                    titleTip: qsTr("Show the photos of this place")
                    onTitleClicked: panel.navigateRequested("place", { name: panel.details.place })
                    subtitle: panel.hasLocation ? qsTr("%1, %2").arg(panel.details.latitude.toLocaleString(Qt.locale(), "f", 5)).arg(panel.details.longitude.toLocaleString(Qt.locale(), "f", 5)) : ""
                }
                Loader {
                    Layout.fillWidth: true
                    Layout.leftMargin: 30
                    Layout.topMargin: -6
                    Layout.preferredHeight: active ? 150 : 0
                    visible: active
                    // Costs nothing without a location (or with the panel closed).
                    active: panel.hasLocation && panel.visible
                    sourceComponent: Rectangle {
                        radius: Theme.radius
                        color: "transparent"
                        border.color: Theme.separator
                        clip: true
                        PlaceMap {
                            anchors.fill: parent
                            anchors.margins: 1
                            latitude: panel.details.latitude
                            longitude: panel.details.longitude
                            zoomLevel: 12
                        }
                    }
                }
                Flow {
                    Layout.fillWidth: true
                    Layout.leftMargin: 30
                    Layout.topMargin: -6
                    visible: panel.hasLocation || panel.canEdit
                    spacing: 14
                    LinkLabel {
                        visible: panel.hasLocation
                        text: qsTr("Open in OpenStreetMap")
                        onClicked: App.openUrl("https://www.openstreetmap.org/?mlat=" + panel.details.latitude + "&mlon="
                                               + panel.details.longitude + "#map=15/" + panel.details.latitude + "/"
                                               + panel.details.longitude)
                    }
                    LinkLabel {
                        visible: panel.canEdit
                        text: panel.hasLocation ? qsTr("Change Location…") : qsTr("Set Location…")
                        onClicked: panel.adjustLocationRequested()
                    }
                }

                InfoRow {
                    iconId: panel.details.isVideo ? "video" : "library"
                    title: panel.details.name || ""
                    subtitle: {
                        const parts = []
                        if (panel.details.width && panel.details.height)
                            parts.push(panel.details.width + " × " + panel.details.height)
                        if (panel.details.size)
                            parts.push(App.formatBytes(panel.details.size))
                        if (panel.details.duration)
                            parts.push(App.formatDuration(panel.details.duration))
                        return parts.join(" · ")
                    }
                }
                // Camera, lens and exposure (Insights' EXIF; read from the server when missing).
                InfoRow {
                    iconId: "photo"
                    readonly property string exposure: panel.facts ? panel.facts.exposure : ""
                    title: panel.facts ? (panel.facts.camera || (exposure.length > 0 ? qsTr("Camera") : "")) : ""
                    subtitle: panel.facts ? [panel.facts.lens, exposure].filter(s => s.length > 0).join("\n") : ""
                }
                InfoRow {
                    iconId: "folder"
                    title: panel.details.directory || ""
                    visible: (panel.details.directory || "").length > 0 && panel.details.isOwn
                }
                InfoRow {
                    iconId: "shared"
                    visible: !panel.details.isOwn && (panel.details.ownerDisplayName || panel.details.ownerId || "").length > 0
                    title: qsTr("Shared by %1").arg(panel.details.ownerDisplayName || panel.details.ownerId || "")
                }

                ChipRow {
                    iconId: "album"
                    heading: qsTr("Albums")
                    model: panel.facts ? panel.facts.albums : []
                    label: entry => entry.title
                    onActivated: entry => panel.navigateRequested("album", { albumId: entry.albumId, title: entry.title })
                }
                ChipRow {
                    iconId: "people"
                    heading: qsTr("People")
                    model: panel.facts ? panel.facts.people : []
                    label: entry => entry.isNamed ? entry.name : qsTr("Unnamed person")
                    onActivated: entry => panel.navigateRequested("person", { name: entry.name, isNamed: entry.isNamed })
                }
                ChipRow {
                    iconId: "tag"
                    heading: qsTr("Tags")
                    model: panel.facts ? panel.facts.tags : []
                    label: entry => entry.name
                    dot: entry => entry.color || ""
                    onActivated: entry => panel.navigateRequested("tag", { tagId: entry.tagId, name: entry.name })
                }

                Item { implicitHeight: Theme.margin }
            }
        }
    }

    /// An icon, a title (optionally a link), a secondary line and small action links.
    component InfoRow: RowLayout {
        id: row
        property string iconId
        property string title
        property string subtitle
        property bool titleLink: false
        property string titleTip
        /// [{text, run}]
        property var actions: []
        signal titleClicked()
        Layout.fillWidth: true
        spacing: Theme.spacingXl
        visible: title.length > 0
        Icon {
            Layout.alignment: Qt.AlignTop
            Layout.topMargin: 1
            iconId: row.iconId
            size: 18
            color: Theme.secondaryText
        }
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 2
            Label {
                id: titleLabel
                Layout.fillWidth: true
                text: row.title
                textFormat: Text.PlainText
                wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                color: row.titleLink ? Theme.accentText : Theme.text
                font.underline: row.titleLink && (titleHover.hovered || activeFocus)
                // A link reaches the keyboard as LinkLabel does: Tab, then Return or Space.
                activeFocusOnTab: row.titleLink
                Keys.onPressed: event => {
                    if (row.titleLink && (event.key === Qt.Key_Return || event.key === Qt.Key_Enter
                                          || event.key === Qt.Key_Space)) {
                        row.titleClicked()
                        event.accepted = true
                    }
                }
                HoverHandler { id: titleHover; enabled: row.titleLink; cursorShape: Qt.PointingHandCursor }
                TapHandler { enabled: row.titleLink; onTapped: row.titleClicked() }
                ToolTip.visible: row.titleLink && (titleHover.hovered || activeFocus) && row.titleTip.length > 0
                ToolTip.delay: 600
                ToolTip.text: row.titleTip
                Accessible.role: row.titleLink ? Accessible.Link : Accessible.StaticText
                Accessible.name: text
                Accessible.description: row.titleLink ? row.titleTip : ""
                Accessible.focusable: row.titleLink
                Accessible.onPressAction: if (row.titleLink) row.titleClicked()
            }
            Label {
                Layout.fillWidth: true
                visible: text.length > 0
                text: row.subtitle
                textFormat: Text.PlainText
                color: Theme.secondaryText
                font: Theme.smallFont
                wrapMode: Text.WrapAtWordBoundaryOrAnywhere
            }
            Flow {
                Layout.fillWidth: true
                Layout.topMargin: 2
                visible: row.actions.length > 0
                spacing: 14
                Repeater {
                    model: row.actions
                    delegate: LinkLabel {
                        required property var modelData
                        text: modelData.text
                        onClicked: modelData.run()
                    }
                }
            }
        }
    }

    /// A small text link ("Adjust Date…").
    component LinkLabel: AbstractButton {
        id: link
        hoverEnabled: true
        padding: 0
        implicitWidth: linkText.implicitWidth
        implicitHeight: linkText.implicitHeight
        Accessible.role: Accessible.Link
        Accessible.name: text
        contentItem: Label {
            id: linkText
            text: link.text
            textFormat: Text.PlainText
            color: Theme.accentText
            font.pixelSize: Theme.smallFont.pixelSize
            font.underline: link.hovered || link.visualFocus
        }
        background: Item {}
        HoverHandler { cursorShape: Qt.PointingHandCursor }
    }

    /// Pick or Reject as a small toggle with its colour when on.
    component FlagButton: AbstractButton {
        id: flag
        property string iconId
        property color tint
        hoverEnabled: true
        implicitWidth: 30
        implicitHeight: 28
        Accessible.name: text
        Accessible.checkable: true
        Accessible.checked: checked
        contentItem: Item {
            Icon {
                anchors.centerIn: parent
                iconId: flag.iconId
                size: 16
                color: flag.checked ? Theme.textOnAccent : Theme.secondaryText
            }
        }
        background: Rectangle {
            radius: height / 2
            color: flag.checked ? flag.tint : flag.hovered ? Theme.placeholder : "transparent"
            border.color: flag.checked ? "transparent" : Theme.separator
        }
        ToolTip.visible: hovered
        ToolTip.delay: 600
        ToolTip.text: text
    }

    /// Albums, people or tags as chips that open their page.
    component ChipRow: RowLayout {
        id: chips
        property string iconId
        property string heading
        property var model: []
        property var label: entry => ""
        property var dot: entry => ""
        signal activated(var entry)
        Layout.fillWidth: true
        spacing: Theme.spacingXl
        visible: model.length > 0
        Icon {
            Layout.alignment: Qt.AlignTop
            Layout.topMargin: Theme.spacingXs
            iconId: chips.iconId
            size: 18
            color: Theme.secondaryText
        }
        Flow {
            id: chipFlow
            Layout.fillWidth: true
            spacing: Theme.spacingS
            Accessible.role: Accessible.List
            Accessible.name: chips.heading
            Repeater {
                model: chips.model
                delegate: AbstractButton {
                    id: chip
                    required property var modelData
                    readonly property string dotColor: chips.dot(modelData)
                    hoverEnabled: true
                    text: chips.label(modelData)
                    implicitHeight: 26
                    implicitWidth: Math.min(chipRow.implicitWidth + 20, chipFlow.width)
                    Accessible.role: Accessible.Link
                    Accessible.name: text
                    contentItem: Item {
                        RowLayout {
                            id: chipRow
                            anchors.verticalCenter: parent.verticalCenter
                            width: Math.min(implicitWidth, parent.width)
                            spacing: 5
                            Rectangle {
                                visible: chip.dotColor.length > 0
                                Layout.preferredWidth: 8
                                Layout.preferredHeight: 8
                                radius: 4
                                color: chip.dotColor.length > 0 ? chip.dotColor : "transparent"
                            }
                            Label {
                                Layout.fillWidth: true
                                text: chip.text
                                textFormat: Text.PlainText
                                elide: Text.ElideRight
                                font: Theme.smallFont
                                color: chip.hovered ? Theme.accentText : Theme.text
                            }
                        }
                    }
                    leftPadding: Theme.spacingL
                    rightPadding: Theme.spacingL
                    background: Rectangle {
                        radius: height / 2
                        color: chip.down ? Qt.rgba(Theme.accent.r, Theme.accent.g, Theme.accent.b, 0.22)
                               : chip.hovered ? Qt.rgba(Theme.accent.r, Theme.accent.g, Theme.accent.b, 0.12)
                               : Theme.placeholder
                        border.color: chip.visualFocus ? Theme.accent : "transparent"
                    }
                    onClicked: chips.activated(modelData)
                    HoverHandler { cursorShape: Qt.PointingHandCursor }
                    ToolTip.visible: hovered && chipRow.width < chipRow.implicitWidth
                    ToolTip.delay: 600
                    ToolTip.text: text
                }
            }
        }
    }
}
