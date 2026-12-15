// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtLocation
import QtPositioning
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// Places as a map (SPEC §7.8, Apple MP-1, §19.1): every geotagged photo of the index, clustered per zoom level in C++;
/// a cluster opens its photos, a single photo the viewer. Raster tiles from the configured server (default
/// OpenStreetMap) with the attribution shown, the app's User-Agent, tiles cached on disk, no prefetching.
Page {
    id: page
    readonly property var grid: null
    readonly property alias clusterModel: clusters
    property bool fitted: false
    property var pendingFileId: 0

    background: Rectangle { color: Theme.contentBackground }

    MapClusterModel {
        id: clusters
        session: App.session
        onPointsChanged: page.fitIfNeeded()
    }

    // The photo of a single-photo marker, for the viewer.
    MediaModel {
        id: singleModel
        session: App.session
        source: "region"
        onItemsReplaced: page.openPending()
    }

    function fitIfNeeded() {
        if (!fitted && clusters.loaded && clusters.bounds.length === 4 && mapLoader.item) {
            fitted = true
            mapLoader.item.fitAll()
        }
    }

    function openPending() {
        if (!pendingFileId || singleModel.count === 0)
            return
        Navigator.openViewer(singleModel, Math.max(0, singleModel.indexOf(pendingFileId)))
        pendingFileId = 0
    }

    function openPhoto(regionKey, fileId) {
        if (!regionKey)
            return
        if (singleModel.key === regionKey && singleModel.loaded) {
            Navigator.openViewer(singleModel, Math.max(0, singleModel.indexOf(fileId)))
            return
        }
        pendingFileId = fileId
        singleModel.key = regionKey
    }

    function openRegion(regionKey, title) {
        StackView.view.push(regionPage, { title: title, source: "region", key: regionKey,
                                          emptyText: qsTr("No photos with a location here.") })
    }

    function openCluster(regionKey, coverId, count) {
        if (count === 1) {
            openPhoto(regionKey, coverId)
            return
        }
        const cover = App.session ? App.session.item(coverId) : ({})
        openRegion(regionKey, cover.place || qsTr("Places"))
    }

    Component { id: regionPage; CollectionPage {} }

    header: PageHeader {
        title: qsTr("Places")
        subtitle: clusters.loaded ? qsTr("%n photo(s) with a location", "", clusters.pointCount) : ""
        leading: PlacesModeSwitch { mode: "map" }

        HeaderButton {
            text: qsTr("Photos in This Area")
            iconId: "grid"
            primary: true
            enabled: clusters.count > 0 && !!mapLoader.item
            onClicked: page.openRegion(mapLoader.item.visibleRegionKey(), qsTr("Photos in This Area"))
        }
        HeaderButton {
            text: qsTr("Show All Photos on the Map")
            iconId: "place"
            enabled: clusters.bounds.length === 4 && !!mapLoader.item
            onClicked: mapLoader.item.fitAll()
        }
        HeaderButton {
            text: qsTr("Zoom Out")
            iconId: "zoom-out"
            enabled: !!mapLoader.item
            onClicked: mapLoader.item.zoomBy(-1)
        }
        HeaderButton {
            text: qsTr("Zoom In")
            iconId: "zoom-in"
            enabled: !!mapLoader.item
            onClicked: mapLoader.item.zoomBy(1)
        }
    }

    // The plugin reads its parameters once: a new tile URL makes a new map.
    Loader {
        id: mapLoader
        anchors.fill: parent
        sourceComponent: mapComponent
        onLoaded: page.fitIfNeeded()
    }
    Connections {
        target: MapSettings
        function onTileUrlChanged() {
            page.fitted = false
            mapLoader.active = false
            mapLoader.active = true
            MapSettings.checkTileServer()
        }
    }

    Component {
        id: mapComponent

        Item {
            id: mapPane
            focus: true

            function fitAll() {
                const b = clusters.bounds
                if (b.length !== 4)
                    return
                const pad = 0.02
                map.fitViewportToGeoShape(QtPositioning.rectangle(QtPositioning.coordinate(Math.min(85, b[2] + pad), b[1] - pad),
                                                                  QtPositioning.coordinate(Math.max(-85, b[0] - pad), b[3] + pad)), 64)
                if (map.zoomLevel > 15)
                    map.zoomLevel = 15
                updateViewport()
            }

            function zoomBy(steps) {
                map.zoomLevel = Math.max(map.minimumZoomLevel, Math.min(map.maximumZoomLevel, map.zoomLevel + steps))
            }

            function visibleBounds() {
                // The world wraps sideways; at low zoom the view can show all longitudes.
                const span = map.width / (256 * Math.pow(2, map.zoomLevel)) * 360
                const tl = map.toCoordinate(Qt.point(0, 0), false)
                const br = map.toCoordinate(Qt.point(map.width, map.height), false)
                let minLat = br.isValid ? br.latitude : -85
                let maxLat = tl.isValid ? tl.latitude : 85
                let minLon = tl.isValid ? tl.longitude : -180
                let maxLon = br.isValid ? br.longitude : 180
                if (span >= 360 || !tl.isValid || !br.isValid) {
                    minLon = -180
                    maxLon = 180
                }
                return [minLat, minLon, maxLat, maxLon]
            }

            function visibleRegionKey() {
                const b = visibleBounds()
                return clusters.regionKey(b[0], b[1], b[2], b[3])
            }

            function updateViewport() {
                if (map.width <= 0 || map.height <= 0)
                    return
                const b = visibleBounds()
                clusters.setViewport(b[0], b[1], b[2], b[3], map.zoomLevel)
            }

            Plugin {
                id: tilePlugin
                name: "osm"
                // Identifies the app to the tile server (OSM tile usage policy).
                PluginParameter { name: "osm.useragent"; value: MapSettings.userAgent }
                PluginParameter { name: "osm.mapping.custom.host"; value: MapSettings.pluginTileUrl }
                PluginParameter { name: "osm.mapping.custom.mapcopyright"; value: "OpenStreetMap" }
                PluginParameter { name: "osm.mapping.custom.datacopyright"; value: "OpenStreetMap contributors" }
                // No requests to Qt's provider repository; no bulk prefetching of neighbouring tiles or levels.
                PluginParameter { name: "osm.mapping.providersrepository.disabled"; value: true }
                PluginParameter { name: "osm.mapping.prefetching_style"; value: "NoPrefetching" }
                PluginParameter { name: "osm.mapping.cache.directory"; value: MapSettings.tileCacheDirectory }
                PluginParameter { name: "osm.mapping.cache.disk.size"; value: 300 * 1024 * 1024 }
            }

            Map {
                id: map
                // d8-quality: the markers' photos are also in the Places grid (Map | Grid), which the keyboard reaches.
                property string a11yKeyboardAlternative: qsTr("Places in Grid mode")
                anchors.fill: parent
                plugin: tilePlugin
                copyrightsVisible: false
                minimumZoomLevel: 1.5
                maximumZoomLevel: 19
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

                onZoomLevelChanged: viewportTimer.restart()
                onCenterChanged: viewportTimer.restart()
                onWidthChanged: viewportTimer.restart()
                onHeightChanged: viewportTimer.restart()

                MapItemView {
                    model: clusters
                    delegate: MapQuickItem {
                        id: marker
                        required property double latitude
                        required property double longitude
                        required property int itemCount
                        required property string coverSource
                        required property string regionKey
                        required property var cover

                        coordinate: QtPositioning.coordinate(latitude, longitude)
                        anchorPoint.x: sourceItem.width / 2
                        anchorPoint.y: sourceItem.height / 2
                        // Fully opaque at every zoom level (Qt fades items in at low levels by default).
                        autoFadeIn: false
                        z: itemCount

                        sourceItem: Item {
                            width: 58
                            height: 58
                            Accessible.role: Accessible.Button
                            Accessible.name: qsTr("%n photo(s)", "", marker.itemCount)

                            Rectangle {
                                anchors.fill: parent
                                anchors.margins: -1
                                radius: 9
                                color: Qt.rgba(0, 0, 0, 0.18)
                            }
                            Rectangle {
                                id: frame
                                anchors.fill: parent
                                radius: 8
                                color: "white"
                                scale: hover.hovered ? 1.06 : 1
                                Behavior on scale { NumberAnimation { duration: Motion.fast } }
                                Rectangle {
                                    anchors.fill: parent
                                    anchors.margins: 3
                                    radius: 5
                                    color: "#d8dde2"
                                    clip: true
                                    Icon {
                                        anchors.centerIn: parent
                                        visible: coverImage.status !== Image.Ready
                                        iconId: "photo"
                                        size: 22
                                        color: "#7a8086"
                                    }
                                    Image {
                                        id: coverImage
                                        anchors.fill: parent
                                        source: marker.coverSource
                                        fillMode: Image.PreserveAspectCrop
                                        sourceSize: Qt.size(256, 256)
                                        asynchronous: true
                                        opacity: status === Image.Ready ? 1 : 0
                                        Behavior on opacity { NumberAnimation { duration: Motion.fade } }
                                    }
                                }
                            }
                            Rectangle {
                                visible: marker.itemCount > 1
                                anchors.right: parent.right
                                anchors.top: parent.top
                                anchors.rightMargin: -8
                                anchors.topMargin: -8
                                height: 22
                                width: Math.max(22, countLabel.implicitWidth + 12)
                                radius: 11
                                color: Theme.accentFill // d8-quality: contrast of the count
                                border.color: "white"
                                border.width: 1.5
                                Label {
                                    id: countLabel
                                    textFormat: Text.PlainText
                                    anchors.centerIn: parent
                                    text: marker.itemCount > 9999 ? Math.round(marker.itemCount / 1000) + "k"
                                                                   : marker.itemCount.toLocaleString(Qt.locale(), "f", 0)
                                    color: "white"
                                    font.pixelSize: Theme.fontSize(11)
                                    font.weight: Font.DemiBold
                                }
                            }
                            HoverHandler {
                                id: hover
                                cursorShape: Qt.PointingHandCursor
                            }
                            TapHandler {
                                onTapped: page.openCluster(marker.regionKey, marker.cover, marker.itemCount)
                            }
                        }
                    }
                }

                // Pinch on touchpads and touch screens zooms around the fingers.
                PinchHandler {
                    id: pinch
                    target: null
                    property var startCentroid
                    grabPermissions: PointerHandler.TakeOverForbidden
                    onActiveChanged: if (active) startCentroid = map.toCoordinate(pinch.centroid.position, false)
                    onScaleChanged: (delta) => {
                        map.zoomLevel = Math.max(map.minimumZoomLevel, Math.min(map.maximumZoomLevel, map.zoomLevel + Math.log2(delta)))
                        map.alignCoordinateToPoint(startCentroid, pinch.centroid.position)
                    }
                }
                // A mouse wheel zooms around the pointer; a touchpad's two-finger scroll pans.
                WheelHandler {
                    id: mouseWheel
                    acceptedDevices: PointerDevice.Mouse
                    onWheel: (event) => {
                        const p = mouseWheel.point.position
                        const anchor = map.toCoordinate(p, false)
                        map.zoomLevel = Math.max(map.minimumZoomLevel, Math.min(map.maximumZoomLevel, map.zoomLevel + event.angleDelta.y / 240))
                        if (anchor.isValid)
                            map.alignCoordinateToPoint(anchor, p)
                    }
                }
                WheelHandler {
                    acceptedDevices: PointerDevice.TouchPad
                    onWheel: (event) => map.pan(-event.pixelDelta.x, -event.pixelDelta.y)
                }
                DragHandler {
                    target: null
                    cursorShape: active ? Qt.ClosedHandCursor : Qt.ArrowCursor
                    onTranslationChanged: (delta) => map.pan(-delta.x, -delta.y)
                }
                TapHandler {
                    acceptedButtons: Qt.LeftButton
                    onDoubleTapped: (eventPoint) => {
                        const anchor = map.toCoordinate(eventPoint.position, false)
                        mapPane.zoomBy(1)
                        if (anchor.isValid)
                            map.alignCoordinateToPoint(anchor, eventPoint.position)
                    }
                }
            }

            Timer {
                id: viewportTimer
                interval: 40
                onTriggered: mapPane.updateViewport()
            }

            Keys.onPressed: (event) => {
                if (event.key === Qt.Key_Plus || event.key === Qt.Key_Equal) { zoomBy(1); event.accepted = true }
                else if (event.key === Qt.Key_Minus) { zoomBy(-1); event.accepted = true }
                else if (event.key === Qt.Key_Left) { map.pan(-80, 0); event.accepted = true }
                else if (event.key === Qt.Key_Right) { map.pan(80, 0); event.accepted = true }
                else if (event.key === Qt.Key_Up) { map.pan(0, -80); event.accepted = true }
                else if (event.key === Qt.Key_Down) { map.pan(0, 80); event.accepted = true }
            }

            // The attribution the tile licence requires (© OpenStreetMap contributors; custom servers serve OSM data
            // too), always visible.
            Label {
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                padding: 3
                leftPadding: Theme.spacingS
                rightPadding: Theme.spacingS
                textFormat: Text.RichText
                text: qsTr("© <a href=\"%1\">OpenStreetMap contributors</a>").arg("https://www.openstreetmap.org/copyright")
                font: Theme.smallFont
                color: "#333333"
                linkColor: "#1a5fb4"
                background: Rectangle { color: Qt.rgba(1, 1, 1, 0.8) }
                onLinkActivated: (link) => App.openUrl(link)
                HoverHandler { cursorShape: Qt.PointingHandCursor }
            }

            Component.onCompleted: {
                updateViewport()
                forceActiveFocus()
            }
        }
    }

    // Empty and error states.
    ColumnLayout {
        anchors.centerIn: parent
        width: Math.min(parent.width - 48, 440)
        visible: clusters.loaded && clusters.pointCount === 0
        spacing: Theme.spacingL
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: emptyColumn.implicitHeight + 32
            radius: Theme.cardRadius
            color: Qt.rgba(Theme.contentBackground.r, Theme.contentBackground.g, Theme.contentBackground.b, 0.94)
            ColumnLayout {
                id: emptyColumn
                anchors.centerIn: parent
                width: parent.width - 32
                spacing: Theme.spacingS
                Icon {
                    Layout.alignment: Qt.AlignHCenter
                    iconId: "place"
                    size: 40
                    color: Theme.tertiaryText
                }
                Label {
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                    text: qsTr("No photos with a location yet")
                    font: Theme.titleFont
                    wrapMode: Text.Wrap
                }
                Label {
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                    text: qsTr("Photos taken with location services on show up on the map.")
                    color: Theme.secondaryText
                    wrapMode: Text.Wrap
                }
            }
        }
    }

    Label {
        textFormat: Text.PlainText
        anchors.top: parent.top
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.topMargin: Theme.spacingXl
        visible: MapSettings.tileError.length > 0
        width: Math.min(implicitWidth, parent.width - 48)
        wrapMode: Text.Wrap
        padding: Theme.spacingM
        leftPadding: Theme.spacingXl
        rightPadding: Theme.spacingXl
        text: qsTr("Map tiles aren't loading (%1). Your photos are still on the map, and Places can show them as a grid.")
              .arg(MapSettings.tileError)
        background: Rectangle {
            radius: Theme.radius + 2
            color: Theme.palette.window
            border.color: Theme.separator
        }
    }

    Component.onCompleted: MapSettings.checkTileServer()
}
