// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick3D
import Nextcloud.Photos

/// The travel globe in Qt Quick 3D (Apple §15.6, Apple TG-2): the earth as a sphere with the travel texture (map, legs,
/// places) made by GlobeModel. Drag to turn it, scroll or pinch to zoom; `flyTo` turns it to a place. Only built when
/// Qt Quick 3D is there; GlobePage shows the flat map otherwise.
Item {
    id: globe
    property string textureSource
    /// What faces the viewer, in degrees.
    property real latitude: 30
    property real longitude: 10
    property real distance: 340
    readonly property real minimumDistance: 130
    readonly property real maximumDistance: 600

    function flyTo(lat, lon) {
        flight.stop()
        flight.toLatitude = Math.max(-80, Math.min(80, lat))
        // The shorter way round.
        let target = lon
        while (target - longitude > 180) target -= 360
        while (target - longitude < -180) target += 360
        flight.toLongitude = target
        flight.start()
    }

    ParallelAnimation {
        id: flight
        property real toLatitude
        property real toLongitude
        NumberAnimation { target: globe; property: "latitude"; to: flight.toLatitude; duration: Motion.moving(900); easing.type: Easing.InOutCubic }
        NumberAnimation { target: globe; property: "longitude"; to: flight.toLongitude; duration: Motion.moving(900); easing.type: Easing.InOutCubic }
        NumberAnimation { target: globe; property: "distance"; to: Math.min(globe.distance, 260); duration: Motion.moving(900); easing.type: Easing.InOutCubic }
    }

    View3D {
        id: view
        anchors.fill: parent
        environment: SceneEnvironment {
            backgroundMode: SceneEnvironment.Color
            clearColor: Theme.dark ? "#0b1016" : "#0f1a26"
            antialiasingMode: SceneEnvironment.MSAA
            antialiasingQuality: SceneEnvironment.High
        }
        PerspectiveCamera {
            position: Qt.vector3d(0, 0, globe.distance)
            clipNear: 1
            clipFar: 5000
        }
        DirectionalLight {
            eulerRotation.x: -25
            eulerRotation.y: -30
            brightness: 1.1
            ambientColor: Qt.rgba(0.45, 0.45, 0.5, 1)
        }
        // Turning the earth: first around its axis (longitude), then towards the viewer (latitude).
        Node {
            eulerRotation.x: globe.latitude
            Node {
                eulerRotation.y: -globe.longitude
                Model {
                    source: "#Sphere"
                    scale: Qt.vector3d(2, 2, 2)
                    materials: PrincipledMaterial {
                        baseColorMap: Texture {
                            source: globe.textureSource
                            generateMipmaps: true
                            mipFilter: Texture.Linear
                        }
                        roughness: 0.85
                        metalness: 0
                    }
                }
            }
        }
    }

    // A soft halo around the earth.
    Rectangle {
        anchors.centerIn: parent
        width: parent.height * 100 / (globe.distance * 0.5774) * 1.06
        height: width
        radius: width / 2
        color: "transparent"
        border.color: Qt.rgba(0.45, 0.7, 1, 0.12)
        border.width: 6
        visible: width < parent.width * 1.5
    }

    DragHandler {
        id: drag
        target: null
        property real startLatitude
        property real startLongitude
        onActiveChanged: if (active) { flight.stop(); startLatitude = globe.latitude; startLongitude = globe.longitude }
        onTranslationChanged: {
            const perPixel = 180 / Math.min(globe.width, globe.height) * globe.distance / 340
            globe.longitude = drag.startLongitude - translation.x * perPixel
            globe.latitude = Math.max(-80, Math.min(80, drag.startLatitude + translation.y * perPixel))
        }
    }
    WheelHandler {
        onWheel: event => globe.distance = Math.max(globe.minimumDistance, Math.min(globe.maximumDistance, globe.distance - event.angleDelta.y * 0.25))
    }
    PinchHandler {
        target: null
        property real startDistance
        onActiveChanged: if (active) startDistance = globe.distance
        onActiveScaleChanged: globe.distance = Math.max(globe.minimumDistance, Math.min(globe.maximumDistance, startDistance / activeScale))
    }
}
