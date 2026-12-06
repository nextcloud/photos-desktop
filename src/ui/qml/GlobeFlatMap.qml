// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtLocation
import QtPositioning
import Nextcloud.Photos

/// The travel map without Qt Quick 3D (Apple §15.6): the Places map's tiles with the trips' legs as great circles and the
/// places as dots (home ringed). Same interface as GlobeView3D (`flyTo`).
Item {
    id: flat
    property var legs: []
    property var places: []
    signal placeClicked(int placeId, string name)

    function flyTo(lat, lon) {
        map.center = QtPositioning.coordinate(lat, lon)
        map.zoomLevel = Math.max(map.zoomLevel, 4)
    }

    Plugin {
        id: tilePlugin
        name: "osm"
        PluginParameter { name: "osm.useragent"; value: MapSettings.userAgent }
        PluginParameter { name: "osm.mapping.custom.host"; value: MapSettings.pluginTileUrl }
        PluginParameter { name: "osm.mapping.custom.mapcopyright"; value: "OpenStreetMap" }
        PluginParameter { name: "osm.mapping.custom.datacopyright"; value: "OpenStreetMap contributors" }
        PluginParameter { name: "osm.mapping.providersrepository.disabled"; value: true }
        PluginParameter { name: "osm.mapping.prefetching_style"; value: "NoPrefetching" }
        PluginParameter { name: "osm.mapping.cache.directory"; value: MapSettings.tileCacheDirectory }
    }

    Map {
        id: map
        anchors.fill: parent
        plugin: tilePlugin
        copyrightsVisible: false
        minimumZoomLevel: 1.2
        zoomLevel: 2
        center: QtPositioning.coordinate(30, 10)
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
        Component.onCompleted: useCustomMapType()

        MapItemView {
            model: flat.legs
            delegate: MapPolyline {
                required property var modelData
                line.width: 2 + Math.min(6, modelData.count * 1.5)
                line.color: "#ff7a1a"
                path: modelData.path.map(p => QtPositioning.coordinate(p[0], p[1]))
                autoFadeIn: false
            }
        }
        MapItemView {
            model: flat.places
            delegate: MapQuickItem {
                id: mapQuickItemDelegate
                required property var modelData
                coordinate: QtPositioning.coordinate(modelData.latitude, modelData.longitude)
                anchorPoint.x: sourceItem.width / 2
                anchorPoint.y: sourceItem.height / 2
                autoFadeIn: false
                sourceItem: Rectangle {
                    width: 10 + Math.min(10, Math.sqrt(mapQuickItemDelegate.modelData.count))
                    height: width
                    radius: width / 2
                    color: mapQuickItemDelegate.modelData.isHome ? "#0082c9" : "#ff7a1a"
                    border.color: "white"
                    border.width: mapQuickItemDelegate.modelData.isHome ? 3 : 2
                    MouseArea {
                        anchors.fill: parent
                        anchors.margins: -6
                        cursorShape: Qt.PointingHandCursor
                        onClicked: flat.placeClicked(mapQuickItemDelegate.modelData.id, mapQuickItemDelegate.modelData.name)
                    }
                }
            }
        }
        WheelHandler { onWheel: event => map.zoomLevel = Math.max(map.minimumZoomLevel, map.zoomLevel + event.angleDelta.y / 240) }
        DragHandler {
            target: null
            property var last
            onActiveChanged: last = centroid.position
            onCentroidChanged: {
                if (!active)
                    return
                map.pan(last.x - centroid.position.x, last.y - centroid.position.y)
                last = centroid.position
            }
        }
    }
    Text {
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: Theme.spacingXs
        text: "© OpenStreetMap contributors"
        font.pixelSize: Theme.fontSize(10)
        color: "#555"
    }
}
