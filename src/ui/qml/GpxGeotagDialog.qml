// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import QtLocation
import QtPositioning
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// Geotag from GPS Track… (SPEC-2026-11-27 §7.1 row §16.4, Apple §16.4.3): load GPX or KML files, adjust the camera clock offset
/// (or let it be suggested), the tolerance and the longest gap to interpolate over, and see the track with each matched
/// photo on the map before anything changes.
Dialog {
    id: dialog
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(parent ? parent.width - 48 : 960, 960)
    height: Math.min(parent ? parent.height - 48 : 680, 680)
    modal: true
    title: gpx.fileIds.length > 0 ? qsTr("Geotag %n Item(s) from a GPS Track", "", gpx.fileIds.length)
                                  : qsTr("Geotag Photos from a GPS Track")
    standardButtons: Dialog.Cancel | Dialog.Ok

    readonly property alias model: gpx
    signal changedMessage(string message, bool canUndo)

    function openFor(ids) {
        gpx.fileIds = ids
        open()
        if (gpx.pointCount === 0)
            fileDialog.open()
    }
    function offsetText(minutes) {
        const sign = minutes < 0 ? "−" : "+"
        const m = Math.abs(minutes)
        return sign + Math.floor(m / 60) + ":" + String(m % 60).padStart(2, "0")
    }

    GpxGeotagModel {
        id: gpx
        session: App.session
        onChanged: message => dialog.changedMessage(message, gpx.canUndo)
        onTrackChanged: Qt.callLater(dialog.fitTrack)
    }

    function fitTrack() {
        const b = gpx.bounds
        if (!mapLoader.item || b.length !== 4)
            return
        const pad = Math.max(0.002, (b[2] - b[0]) * 0.1)
        mapLoader.item.fitViewportToGeoShape(QtPositioning.rectangle(QtPositioning.coordinate(b[2] + pad, b[1] - pad),
                                                                     QtPositioning.coordinate(b[0] - pad, b[3] + pad)), 24)
    }

    Component.onCompleted: {
        const ok = standardButton(Dialog.Ok)
        if (ok) {
            ok.text = qsTr("Set Locations")
            ok.enabled = Qt.binding(() => gpx.matches.length > 0 && gpx.available)
        }
    }
    onAccepted: gpx.apply()

    FileDialog {
        id: fileDialog
        title: qsTr("Choose GPS Tracks")
        fileMode: FileDialog.OpenFiles
        nameFilters: [qsTr("GPS tracks (*.gpx *.kml)"), qsTr("All files (*)")]
        onAccepted: gpx.load(selectedFiles)
    }

    RowLayout {
        anchors.fill: parent
        spacing: Theme.spacingXl

        ColumnLayout {
            Layout.preferredWidth: 330
            Layout.maximumWidth: 330
            Layout.fillHeight: true
            spacing: Theme.spacingM

            RowLayout {
                spacing: Theme.spacingS
                IconButton {
                    text: qsTr("Add Track…")
                    iconId: "route"
                    onClicked: fileDialog.open()
                }
                //: Button: removes the loaded GPS tracks from the list
                Button { text: qsTr("Clear"); enabled: gpx.pointCount > 0; onClicked: gpx.clear() }
                BusyIndicator { implicitWidth: 20; implicitHeight: 20; running: gpx.loading; visible: running }
            }
            Label {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                visible: gpx.pointCount > 0
                text: (gpx.trackName.length > 0 ? gpx.trackName + " · " : "") + qsTr("%n point(s)", "", gpx.pointCount)
                      + "\n" + new Date(gpx.trackStart * 1000).toLocaleString(Qt.locale(), Locale.ShortFormat)
                      + " – " + new Date(gpx.trackEnd * 1000).toLocaleString(Qt.locale(), Locale.ShortFormat)
            }
            Label {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                visible: gpx.error.length > 0
                color: Theme.danger
                text: gpx.error
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                visible: !gpx.available
                color: Theme.danger
                text: qsTr("This server cannot change locations (Nextcloud 35 or later is needed).")
            }

            Label { textFormat: Text.PlainText; text: qsTr("Camera clock: %1").arg(dialog.offsetText(gpx.offsetMinutes)); font: Theme.sectionFont }
            RowLayout {
                Layout.fillWidth: true
                Slider {
                    id: offsetSlider
                    Layout.fillWidth: true
                    from: -14 * 60
                    to: 14 * 60
                    stepSize: 15
                    snapMode: Slider.SnapAlways
                    value: gpx.offsetMinutes
                    onMoved: gpx.offsetMinutes = Math.round(value)
                }
                SpinBox {
                    from: -14 * 60
                    to: 14 * 60
                    editable: true
                    value: gpx.offsetMinutes
                    onValueModified: gpx.offsetMinutes = value
                    // linux-pass: 100 px is the Mac's compact spin box; Fusion/Breeze/Fluent put −/+ beside the field.
                    Layout.preferredWidth: Theme.isMac ? 100 : -1
                }
            }
            Button {
                text: qsTr("Suggest Offset")
                enabled: gpx.pointCount > 0
                onClicked: if (!gpx.suggestOffset()) dialog.changedMessage(qsTr("No offset puts these photos on the track."), false)
            }
            GridLayout {
                columns: 3
                columnSpacing: Theme.spacingS
                Label { text: qsTr("Tolerance:") }
                SpinBox { from: 1; to: 60; editable: true; value: gpx.toleranceMinutes; onValueModified: gpx.toleranceMinutes = value }
                Label { text: qsTr("min") }
                Label { text: qsTr("Interpolate over gaps up to:") }
                SpinBox { from: 1; to: 240; editable: true; value: gpx.maxGapMinutes; onValueModified: gpx.maxGapMinutes = value }
                Label { text: qsTr("min") }
            }
            CheckBox {
                text: qsTr("Only items without a location")
                checked: gpx.onlyWithoutLocation
                onToggled: gpx.onlyWithoutLocation = checked
            }
            Label {
                textFormat: Text.PlainText
                font: Theme.sectionFont
                text: qsTr("%1 of %2 on the track").arg(gpx.matches.length).arg(gpx.candidateCount)
            }
            ListView {
                id: matchList
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                model: gpx.matches
                ScrollBar.vertical: ScrollBar {}
                delegate: RowLayout {
                    id: rowDelegate
                    required property var modelData
                    width: matchList.width - 12
                    spacing: Theme.spacingS
                    Image {
                        Layout.preferredWidth: 36
                        Layout.preferredHeight: 36
                        fillMode: Image.PreserveAspectCrop
                        asynchronous: true
                        sourceSize: Qt.size(72, 72)
                        source: "image://photos/" + rowDelegate.modelData.fileId + "/256?etag=" + encodeURIComponent(rowDelegate.modelData.etag)
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 0
                        Label { textFormat: Text.PlainText; Layout.fillWidth: true; elide: Text.ElideMiddle; text: rowDelegate.modelData.name }
                        Label {
                            textFormat: Text.PlainText
                            font: Theme.smallFont
                            color: Theme.secondaryText
                            text: Qt.formatTime(new Date(rowDelegate.modelData.time * 1000), "HH:mm") + " · "
                                  + (rowDelegate.modelData.interpolated ? qsTr("between two points") : qsTr("%1 min from a point").arg(rowDelegate.modelData.minutes.toLocaleString(Qt.locale(), "f", 1)))
                        }
                    }
                }
            }
        }

        Loader {
            id: mapLoader
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumWidth: 300
            active: dialog.visible
            onLoaded: Qt.callLater(dialog.fitTrack)
            sourceComponent: Map {
                id: map
                plugin: Plugin {
                    name: "osm"
                    PluginParameter { name: "osm.useragent"; value: MapSettings.userAgent }
                    PluginParameter { name: "osm.mapping.custom.host"; value: MapSettings.pluginTileUrl }
                    PluginParameter { name: "osm.mapping.providersrepository.disabled"; value: true }
                    PluginParameter { name: "osm.mapping.prefetching_style"; value: "NoPrefetching" }
                    PluginParameter { name: "osm.mapping.cache.directory"; value: MapSettings.tileCacheDirectory }
                }
                copyrightsVisible: false
                zoomLevel: 2
                minimumZoomLevel: 1.5
                maximumZoomLevel: 19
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

                WheelHandler {
                    onWheel: event => map.zoomLevel = Math.max(map.minimumZoomLevel, Math.min(map.maximumZoomLevel,
                                                               map.zoomLevel + event.angleDelta.y / 240))
                }
                DragHandler {
                    target: null
                    property point last
                    onActiveChanged: last = centroid.position
                    onCentroidChanged: {
                        if (!active) return
                        map.pan(last.x - centroid.position.x, last.y - centroid.position.y)
                        last = centroid.position
                    }
                }

                MapPolyline {
                    line.width: 4
                    line.color: Theme.accent
                    path: gpx.trackPath.map(p => QtPositioning.coordinate(p[0], p[1]))
                }
                MapItemView {
                    model: gpx.matches
                    delegate: MapQuickItem {
                        required property var modelData
                        coordinate: QtPositioning.coordinate(modelData.latitude, modelData.longitude)
                        anchorPoint.x: 9
                        anchorPoint.y: 9
                        sourceItem: Rectangle {
                            width: 18
                            height: 18
                            radius: height / 2
                            color: "white"
                            border.color: Theme.danger
                            border.width: 3
                        }
                    }
                }
            }
        }
    }
}
