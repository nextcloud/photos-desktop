// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtLocation
import QtPositioning
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// viewer: a map with one pin, from the app's tile server (Settings › Map, SPEC §7.8): the info panel's mini map (still)
/// and the location picker of Adjust Location… (`interactive`: drag to pan, wheel or +/− to zoom, click or drag the pin
/// to choose the place). Only map tiles are loaded; no place search, no geocoding.
Item {
    id: root

    property real latitude: NaN
    property real longitude: NaN
    property bool interactive: false
    property real zoomLevel: 13
    readonly property bool hasPosition: !isNaN(latitude) && !isNaN(longitude)
    /// The map (recreated when the tile server changes; null for a moment then).
    readonly property var map: mapLoader.item
    /// A place chosen on the map (`interactive`).
    signal picked(real latitude, real longitude)

    /// Shows the pin in the middle (the picker re-centres only when asked, so a click doesn't move the map under it).
    function centerOnPin(zoom) {
        if (!hasPosition || !map)
            return
        map.center = QtPositioning.coordinate(latitude, longitude)
        if (zoom !== undefined)
            map.zoomLevel = zoom
    }

    implicitHeight: 160
    clip: true

    // The plugin reads its parameters once: a new tile URL makes a new map (as on the Places map).
    Loader {
        id: mapLoader
        anchors.fill: parent
        sourceComponent: Map {
            id: map
            anchors.fill: parent
            plugin: Plugin {
                name: "osm"
                PluginParameter { name: "osm.useragent"; value: MapSettings.userAgent }
                PluginParameter { name: "osm.mapping.custom.host"; value: MapSettings.pluginTileUrl }
                PluginParameter { name: "osm.mapping.custom.mapcopyright"; value: "OpenStreetMap" }
                PluginParameter { name: "osm.mapping.custom.datacopyright"; value: "OpenStreetMap contributors" }
                PluginParameter { name: "osm.mapping.providersrepository.disabled"; value: true }
                PluginParameter { name: "osm.mapping.prefetching_style"; value: "NoPrefetching" }
                PluginParameter { name: "osm.mapping.cache.directory"; value: MapSettings.tileCacheDirectory }
            }
            copyrightsVisible: false
            zoomLevel: root.zoomLevel
            minimumZoomLevel: 1.5
            maximumZoomLevel: 19
            center: root.hasPosition ? QtPositioning.coordinate(root.latitude, root.longitude) : QtPositioning.coordinate(30, 10)
            color: Theme.mapBackground
            function useCustomMapType() {
                for (let i = 0; i < supportedMapTypes.length; ++i) {
                    if (supportedMapTypes[i].style === MapType.CustomMap) {
                        activeMapType = supportedMapTypes[i]
                        return
                    }
                }
            }
            onSupportedMapTypesChanged: useCustomMapType()
            Component.onCompleted: {
                useCustomMapType()
                // The picker is moved by hand: the centre stops following the position.
                if (root.interactive)
                    center = center
            }

            WheelHandler {
                enabled: root.interactive
                onWheel: event => map.zoomLevel = Math.max(map.minimumZoomLevel, Math.min(map.maximumZoomLevel,
                                                           map.zoomLevel + event.angleDelta.y / 240))
            }
            DragHandler {
                enabled: root.interactive
                target: null
                property point last
                onActiveChanged: last = centroid.position
                onCentroidChanged: {
                    if (!active)
                        return
                    map.pan(last.x - centroid.position.x, last.y - centroid.position.y)
                    last = centroid.position
                }
            }
            TapHandler {
                enabled: root.interactive
                onTapped: eventPoint => {
                    const c = map.toCoordinate(eventPoint.position, false)
                    if (c.isValid)
                        root.picked(c.latitude, c.longitude)
                }
            }

            MapQuickItem {
                id: pin
                visible: root.hasPosition
                coordinate: root.hasPosition ? QtPositioning.coordinate(root.latitude, root.longitude) : QtPositioning.coordinate()
                anchorPoint.x: dot.width / 2
                anchorPoint.y: dot.height / 2
                autoFadeIn: false
                z: 2
                sourceItem: Item {
                    id: dot
                    width: 22
                    height: 22
                    Rectangle {
                        anchors.centerIn: parent
                        width: 22
                        height: 22
                        radius: height / 2
                        color: Qt.rgba(0, 0, 0, 0.18) // a soft halo, so the pin reads on light and dark tiles
                    }
                    Rectangle {
                        anchors.centerIn: parent
                        width: 16
                        height: 16
                        radius: height / 2
                        color: Theme.accent
                        border.width: 3
                        border.color: "white"
                    }
                    // The pin can be dragged to the place in the picker.
                    DragHandler {
                        id: pinDrag
                        enabled: root.interactive
                        target: dot
                        onActiveChanged: {
                            if (active)
                                return
                            const p = dot.mapToItem(map, dot.width / 2, dot.height / 2)
                            dot.x = 0
                            dot.y = 0
                            const c = map.toCoordinate(p, false)
                            if (c.isValid)
                                root.picked(c.latitude, c.longitude)
                        }
                    }
                    HoverHandler { enabled: root.interactive; cursorShape: Qt.OpenHandCursor }
                }
            }
        }
    }
    Connections {
        target: MapSettings
        function onTileUrlChanged() {
            mapLoader.active = false
            mapLoader.active = true
        }
    }

    // The attribution the tile licence requires (as on the Places map).
    Label {
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        padding: 2
        leftPadding: 5
        rightPadding: 5
        textFormat: Text.RichText
        text: qsTr("© <a href=\"%1\">OpenStreetMap contributors</a>").arg("https://www.openstreetmap.org/copyright")
        font.pixelSize: Theme.fontSize(10)
        color: "#333333"
        linkColor: "#1a5fb4"
        background: Rectangle { color: Qt.rgba(1, 1, 1, 0.8) }
        onLinkActivated: link => App.openUrl(link)
        HoverHandler { cursorShape: Qt.PointingHandCursor }
    }

    // Zoom buttons of the picker.
    Column {
        visible: root.interactive
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: Theme.spacingM
        spacing: Theme.spacingXs
        Repeater {
            model: [{ label: "+", step: 1, tip: qsTr("Zoom In") }, { label: "−", step: -1, tip: qsTr("Zoom Out") }]
            delegate: AbstractButton {
                id: abstractButtonDelegate
                required property var modelData
                width: 28
                height: 28
                focusPolicy: Qt.NoFocus
                hoverEnabled: true
                text: modelData.tip
                Accessible.name: text
                contentItem: Label {
                    textFormat: Text.PlainText
                    text: abstractButtonDelegate.modelData.label
                    color: "#222222"
                    font.pixelSize: 18
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
                background: Rectangle {
                    radius: 6
                    color: parent.hovered ? "white" : Qt.rgba(1, 1, 1, 0.88)
                    border.color: Qt.rgba(0, 0, 0, 0.18)
                }
                onClicked: {
                    const map = root.map
                    if (map)
                        map.zoomLevel = Math.max(map.minimumZoomLevel, Math.min(map.maximumZoomLevel,
                                                                                Math.round(map.zoomLevel) + modelData.step))
                }
                ToolTip.visible: hovered
                ToolTip.delay: 600
                ToolTip.text: text
            }
        }
    }
}
