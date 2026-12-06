// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// File › Import Library… (SPEC-2026-11-27 §7.1 row §15.7, Apple §15.7 "Bring everything home"): pick Google Takeout or iCloud
/// Photos exports (folders or ZIP parts) or any folder, see what they hold, choose where it goes, import without
/// duplicates (pause and resume), and end with "Welcome home".
ApplicationWindow {
    id: win
    // Right-to-left languages: the whole window mirrors (SPEC §9.2); Icon mirrors the arrows that say a direction.
    LayoutMirroring.enabled: Application.layoutDirection === Qt.RightToLeft
    LayoutMirroring.childrenInherit: true
    width: 860
    height: 680
    minimumWidth: 620
    minimumHeight: 480
    title: qsTr("Import Library")
    color: csdChrome.radius > 0 ? "transparent" : Theme.contentBackground
    // linux-pass: frameless on GNOME, where the PageHeader is the header bar (client-side decorations).
    flags: Csd.enabled ? (Qt.Window | Qt.FramelessWindowHint) : Qt.Window
    CsdWindowChrome { id: csdChrome }

    readonly property alias importer: importer
    readonly property var plan: importer.plan
    readonly property var result: importer.result

    LibraryImportModel {
        id: importer
        session: App.session
    }

    function yearsText(map) {
        if (!map.firstYear)
            return ""
        return map.firstYear === map.lastYear ? qsTr("from %1").arg(map.firstYear)
                                              : qsTr("from %1 to %2").arg(map.firstYear).arg(map.lastYear)
    }

    header: PageHeader {
        cornerRadius: csdChrome.radius // linux-pass
        title: win.title
        subtitle: importer.phase === "ready" ? qsTr("%n photo(s) and video(s) found", "", win.plan.total || 0)
                  : importer.phase === "running" ? qsTr("Importing…")
                  : importer.phase === "paused" ? qsTr("Paused")
                  : importer.phase === "done" ? qsTr("Finished") : ""
        HeaderButton {
            text: qsTr("Add Folder…")
            iconId: "folder"
            visible: importer.phase === "start" || importer.phase === "ready"
            onClicked: folderDialog.open()
        }
        HeaderButton {
            text: qsTr("Add ZIP Files…")
            iconId: "add"
            visible: importer.zipAvailable && (importer.phase === "start" || importer.phase === "ready")
            onClicked: zipDialog.open()
        }
    }

    FolderDialog {
        id: folderDialog
        title: qsTr("Choose an Export or Folder")
        onAccepted: importer.addSources([selectedFolder])
    }
    FileDialog {
        id: zipDialog
        title: qsTr("Choose ZIP Files")
        fileMode: FileDialog.OpenFiles
        nameFilters: [qsTr("ZIP archives (*.zip)")]
        onAccepted: importer.addSources(selectedFiles)
    }

    // MARK: Start
    ScrollView {
        anchors.fill: parent
        visible: importer.phase === "start"
        contentWidth: availableWidth
        ColumnLayout {
            width: parent.width
            spacing: 14
            Item { implicitHeight: 8 }
            Label {
                Layout.leftMargin: Theme.margin
                Layout.rightMargin: Theme.margin
                text: qsTr("Bring everything home")
                font: Theme.titleFont
            }
            Label {
                Layout.fillWidth: true
                Layout.leftMargin: Theme.margin
                Layout.rightMargin: Theme.margin
                wrapMode: Text.Wrap
                color: Theme.secondaryText
                text: qsTr("Import your photos from other services into your Nextcloud. Photos that are there already are not uploaded again; dates, places, captions, favourites and albums come along.")
            }
            Frame {
                visible: !!importer.unfinished.key
                Layout.fillWidth: true
                Layout.leftMargin: Theme.margin
                Layout.rightMargin: Theme.margin
                RowLayout {
                    anchors.fill: parent
                    spacing: Theme.spacingL
                    Label {
                        textFormat: Text.PlainText
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        text: qsTr("An import did not finish: %1").arg((importer.unfinished.sources || []).join(", "))
                    }
                    Button { text: qsTr("Discard"); onClicked: importer.discardUnfinished() }
                    Button { text: qsTr("Resume Import"); highlighted: true; onClicked: importer.resumeUnfinished() }
                }
            }
            Repeater {
                model: [
                    { title: qsTr("Google Photos"), text: qsTr("At takeout.google.com choose Google Photos and export. Pick the ZIP parts as they are, or the unpacked Takeout folder."), link: "https://takeout.google.com" },
                    { title: qsTr("iCloud Photos"), text: qsTr("At privacy.apple.com choose “Request a copy of your data” › iCloud Photos. Pick the “iCloud Photos Part … of …” ZIP files or folders."), link: "https://privacy.apple.com" },
                    { title: qsTr("Any other folder"), text: qsTr("Photos and videos in any folder are imported as they are, with the dates they carry."), link: "" }
                ]
                delegate: ColumnLayout {
                    id: columnDelegate
                    required property var modelData
                    Layout.fillWidth: true
                    Layout.leftMargin: Theme.margin
                    Layout.rightMargin: Theme.margin
                    spacing: 2
                    Label { textFormat: Text.PlainText; text: columnDelegate.modelData.title; font: Theme.sectionFont }
                    Label { textFormat: Text.PlainText; Layout.fillWidth: true; wrapMode: Text.Wrap; color: Theme.secondaryText; text: columnDelegate.modelData.text }
                    Label {
                        visible: columnDelegate.modelData.link.length > 0
                        textFormat: Text.RichText // the fixed links of the list above
                        text: "<a href=\"" + columnDelegate.modelData.link + "\">" + columnDelegate.modelData.link + "</a>"
                        linkColor: Theme.accent
                        onLinkActivated: link => Qt.openUrlExternally(link)
                    }
                }
            }
            Label {
                visible: !importer.zipAvailable
                Layout.fillWidth: true
                Layout.leftMargin: Theme.margin
                Layout.rightMargin: Theme.margin
                wrapMode: Text.Wrap
                color: Theme.secondaryText
                text: qsTr("This build cannot read ZIP files: unpack the export first.")
            }
            RowLayout {
                Layout.leftMargin: Theme.margin
                spacing: Theme.spacingM
                Button { text: qsTr("Choose Folder…"); highlighted: true; onClicked: folderDialog.open() }
                Button { text: qsTr("Choose ZIP Files…"); visible: importer.zipAvailable; onClicked: zipDialog.open() }
            }
        }
    }

    // MARK: Reading
    ColumnLayout {
        anchors.centerIn: parent
        visible: importer.phase === "scanning"
        spacing: Theme.spacingXl
        BusyIndicator { Layout.alignment: Qt.AlignHCenter; running: parent.visible }
        Label { Layout.alignment: Qt.AlignHCenter; text: qsTr("Reading the exports…"); color: Theme.secondaryText }
    }

    // MARK: Ready
    ScrollView {
        anchors.fill: parent
        anchors.bottomMargin: footerBar.height
        visible: importer.phase === "ready"
        contentWidth: availableWidth
        ColumnLayout {
            width: parent.width
            spacing: Theme.spacingXl
            Item { implicitHeight: 6 }
            Label {
                textFormat: Text.PlainText
                Layout.leftMargin: Theme.margin
                text: qsTr("%n photo(s)", "", win.plan.photos || 0) + " · " + qsTr("%n video(s)", "", win.plan.videos || 0)
                      + " · " + App.formatBytes(win.plan.bytes || 0)
                font: Theme.titleFont
            }
            Label {
                textFormat: Text.PlainText
                Layout.leftMargin: Theme.margin
                visible: text.length > 0
                color: Theme.secondaryText
                text: [win.yearsText(win.plan),
                       (win.plan.albums || []).length > 0 ? qsTr("%n album(s)", "", win.plan.albums.length) : ""].filter(s => s.length > 0).join(" · ")
            }
            Flow {
                Layout.fillWidth: true
                Layout.leftMargin: Theme.margin
                Layout.rightMargin: Theme.margin
                spacing: Theme.spacingS
                Repeater {
                    model: win.plan.sources || []
                    delegate: Rectangle {
                        id: cellDelegate
                        required property var modelData
                        radius: height / 2
                        color: Theme.placeholder
                        implicitHeight: chip.implicitHeight + 8
                        implicitWidth: chip.implicitWidth + 20
                        Label { id: chip; textFormat: Text.PlainText; anchors.centerIn: parent; text: cellDelegate.modelData.name + "  " + cellDelegate.modelData.count }
                    }
                }
            }
            Label {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                Layout.leftMargin: Theme.margin
                Layout.rightMargin: Theme.margin
                wrapMode: Text.Wrap
                color: Theme.secondaryText
                visible: (win.plan.duplicatesInExport || 0) + (win.plan.duplicatesAcrossSources || 0) > 0
                text: qsTr("%n copy(ies) in album folders or in two exports will be imported once.", "",
                           (win.plan.duplicatesInExport || 0) + (win.plan.duplicatesAcrossSources || 0))
            }
            Label {
                Layout.leftMargin: Theme.margin
                text: qsTr("Albums")
                font: Theme.sectionFont
                visible: (win.plan.albums || []).length > 0
            }
            Label {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                Layout.leftMargin: Theme.margin
                Layout.rightMargin: Theme.margin
                wrapMode: Text.Wrap
                visible: (win.plan.albums || []).length > 0
                text: (win.plan.albums || []).join(", ")
            }
            //: Section heading: where the imported photos go on the server
            Label { Layout.leftMargin: Theme.margin; text: qsTr("Where"); font: Theme.sectionFont }
            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: Theme.margin
                Layout.rightMargin: Theme.margin
                spacing: Theme.spacingM
                Label { text: qsTr("Folder:") }
                TextField {
                    id: destinationField
                    Layout.fillWidth: true
                    text: importer.destination
                    onEditingFinished: importer.destination = text
                }
            }
            CheckBox {
                Layout.leftMargin: Theme.margin
                text: qsTr("A folder per service and year (“Google Photos/2024”)")
                checked: importer.byYear
                onToggled: importer.byYear = checked
            }
            Label {
                Layout.fillWidth: true
                Layout.leftMargin: Theme.margin
                Layout.rightMargin: Theme.margin
                visible: importer.outsideTimeline
                wrapMode: Text.Wrap
                color: Theme.danger
                text: qsTr("This folder is not one of your timeline folders: the photos will not show in the library.")
            }
            Label {
                Layout.leftMargin: Theme.margin
                text: qsTr("Not imported")
                font: Theme.sectionFont
                visible: (win.plan.skipped || []).length > 0
            }
            Repeater {
                model: win.plan.skipped || []
                delegate: Label {
                    textFormat: Text.PlainText
                    required property var modelData
                    Layout.fillWidth: true
                    Layout.leftMargin: Theme.margin
                    Layout.rightMargin: Theme.margin
                    wrapMode: Text.Wrap
                    color: Theme.secondaryText
                    text: importer.reasonText(modelData.reason) + ": " + modelData.count
                          + (modelData.examples.length > 0 ? " (" + modelData.examples.join(", ") + ")" : "")
                }
            }
            //: Section heading: the folders and archives chosen for import
            Label { Layout.leftMargin: Theme.margin; text: qsTr("Chosen"); font: Theme.sectionFont }
            Repeater {
                model: importer.sources
                delegate: RowLayout {
                    id: rowDelegate
                    required property string modelData
                    required property int index
                    Layout.fillWidth: true
                    Layout.leftMargin: Theme.margin
                    Layout.rightMargin: Theme.margin
                    Label { textFormat: Text.PlainText; Layout.fillWidth: true; elide: Text.ElideMiddle; text: rowDelegate.modelData }
                    IconToolButton {
                        iconId: "close"
                        ToolTip.text: qsTr("Remove")
                        ToolTip.visible: hovered || visualFocus
                        Accessible.name: ToolTip.text
                        onClicked: importer.removeSource(rowDelegate.index)
                    }
                }
            }
            Item { implicitHeight: 8 }
        }
    }

    // MARK: Running
    ColumnLayout {
        anchors.centerIn: parent
        width: Math.min(parent.width - 2 * Theme.margin, 520)
        visible: importer.phase === "running" || importer.phase === "paused"
        spacing: Theme.spacingXl
        Label {
            textFormat: Text.PlainText
            Layout.alignment: Qt.AlignHCenter
            text: importer.phase === "paused" ? qsTr("Import paused") : qsTr("Bringing your photos home…")
            font: Theme.titleFont
        }
        ProgressBar {
            Layout.fillWidth: true
            from: 0
            to: Math.max(1, importer.progress.total || 0)
            value: importer.progress.done || 0
            indeterminate: importer.phase === "running" && !importer.progress.total
        }
        Label {
            textFormat: Text.PlainText
            Layout.alignment: Qt.AlignHCenter
            text: qsTr("%1 of %2").arg(importer.progress.done || 0).arg(importer.progress.total || 0)
        }
        Label {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            elide: Text.ElideMiddle
            color: Theme.secondaryText
            visible: importer.phase === "running" && !!importer.progress.current
            text: importer.progress.current || ""
        }
        Label {
            textFormat: Text.PlainText
            Layout.alignment: Qt.AlignHCenter
            color: Theme.secondaryText
            text: qsTr("%1 uploaded · %2 already there · %3 failed").arg(importer.progress.uploaded || 0)
                      .arg(importer.progress.matched || 0).arg(importer.progress.failed || 0)
        }
        Label {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            visible: importer.error.length > 0
            wrapMode: Text.Wrap
            horizontalAlignment: Text.AlignHCenter
            color: Theme.danger
            text: importer.error
        }
    }

    // MARK: Welcome home
    ScrollView {
        anchors.fill: parent
        anchors.bottomMargin: footerBar.height
        visible: importer.phase === "done"
        contentWidth: availableWidth
        ColumnLayout {
            width: parent.width
            spacing: Theme.spacingL
            Item { implicitHeight: 20 }
            // The imported photos fan out like prints.
            Item {
                Layout.alignment: Qt.AlignHCenter
                implicitWidth: 260
                implicitHeight: 120
                Repeater {
                    model: 3
                    delegate: Rectangle {
                        id: cellDelegate2
                        required property int index
                        width: 110
                        height: 90
                        x: 75 + (index - 1) * 60
                        y: 15 + Math.abs(index - 1) * 6
                        rotation: (index - 1) * 9
                        radius: 4
                        color: "white"
                        border.color: Theme.separator
                        readonly property var sample: (win.result.samples || [])[index]
                        Image {
                            anchors.fill: parent
                            anchors.margins: Theme.spacingS
                            fillMode: Image.PreserveAspectCrop
                            asynchronous: true
                            source: parent.sample ? "image://photos/" + parent.sample + "/256"
                                                  : "qrc:/qt/qml/Nextcloud/Photos/icons/" + ["photo", "place", "album"][cellDelegate2.index] + ".svg"
                            sourceSize: parent.sample ? Qt.size(256, 256) : Qt.size(64, 64)
                            opacity: parent.sample ? 1 : 0.35
                        }
                    }
                }
            }
            Label {
                Layout.alignment: Qt.AlignHCenter
                text: qsTr("Welcome home")
                font.pixelSize: Theme.titleFont.pixelSize * 1.6
                font.weight: Font.DemiBold
            }
            Label {
                textFormat: Text.PlainText
                Layout.alignment: Qt.AlignHCenter
                text: qsTr("%n photo(s) and video(s)", "", (win.result.uploaded || 0) + (win.result.matched || 0))
                font: Theme.titleFont
            }
            Label {
                textFormat: Text.PlainText
                Layout.alignment: Qt.AlignHCenter
                color: Theme.secondaryText
                text: [(win.result.albums || []).length > 0 ? qsTr("%n album(s)", "", win.result.albums.length) : "",
                       win.yearsText(win.result)].filter(s => s.length > 0).join(" · ")
            }
            Label {
                Layout.alignment: Qt.AlignHCenter
                font: Theme.sectionFont
                color: (win.result.notImported || 0) > 0 ? Theme.danger : Theme.accent
                text: (win.result.notImported || 0) > 0 ? qsTr("%n not imported — see below", "", win.result.notImported)
                                                        : qsTr("Nothing lost")
            }
            GridLayout {
                Layout.alignment: Qt.AlignHCenter
                Layout.topMargin: Theme.spacingM
                columns: 2
                columnSpacing: 24
                rowSpacing: Theme.spacingXs
                Repeater {
                    model: [
                        //: Row of the import's result: number of files uploaded
                        [qsTr("Uploaded"), win.result.uploaded || 0],
                        [qsTr("Already on your Nextcloud"), win.result.matched || 0],
                        [qsTr("Copies imported once"), (win.result.duplicatesInExport || 0) + (win.result.duplicatesAcrossSources || 0)],
                        [qsTr("Favourites"), win.result.favorites || 0],
                        [qsTr("Captions"), win.result.captions || 0],
                        [qsTr("Places given back"), win.result.locations || 0],
                        [qsTr("Archived"), win.result.archived || 0],
                        //: Row of the import's result: number of files that failed
                        [qsTr("Failed"), win.result.failed || 0]
                    ]
                    delegate: RowLayout {
                        id: rowDelegate2
                        required property var modelData
                        Layout.columnSpan: 1
                        spacing: Theme.spacingM
                        Label { textFormat: Text.PlainText; text: rowDelegate2.modelData[0]; color: Theme.secondaryText; Layout.preferredWidth: 200 }
                        Label { textFormat: Text.PlainText; text: String(rowDelegate2.modelData[1]); font.weight: Font.DemiBold }
                    }
                }
            }
            Label {
                Layout.leftMargin: Theme.margin
                Layout.topMargin: Theme.spacingM
                text: qsTr("Left out")
                font: Theme.sectionFont
                visible: (win.result.skipped || []).length > 0 || (win.result.failures || []).length > 0
            }
            Repeater {
                model: win.result.skipped || []
                delegate: Label {
                    textFormat: Text.PlainText
                    required property var modelData
                    Layout.fillWidth: true
                    Layout.leftMargin: Theme.margin
                    Layout.rightMargin: Theme.margin
                    wrapMode: Text.Wrap
                    color: Theme.secondaryText
                    text: importer.reasonText(modelData.reason) + ": " + modelData.count
                          + (modelData.examples.length > 0 ? " (" + modelData.examples.join(", ") + ")" : "")
                }
            }
            Repeater {
                model: win.result.failures || []
                delegate: Label {
                    textFormat: Text.PlainText
                    required property string modelData
                    Layout.fillWidth: true
                    Layout.leftMargin: Theme.margin
                    Layout.rightMargin: Theme.margin
                    wrapMode: Text.Wrap
                    color: Theme.danger
                    text: modelData
                }
            }
            Item { implicitHeight: 8 }
        }
    }

    // MARK: Buttons
    Rectangle {
        id: footerBar
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: buttons.implicitHeight + 2 * 12
        color: Theme.contentBackground
        visible: importer.phase !== "start" && importer.phase !== "scanning"
        Rectangle { anchors.top: parent.top; width: parent.width; height: 1; color: Theme.separator }
        RowLayout {
            id: buttons
            anchors.fill: parent
            anchors.margins: Theme.spacingXl
            anchors.leftMargin: Theme.margin
            anchors.rightMargin: Theme.margin
            spacing: Theme.spacingM
            Button {
                text: qsTr("Show Report")
                visible: importer.phase === "done"
                onClicked: importer.openReport()
            }
            Item { Layout.fillWidth: true }
            Button {
                text: qsTr("Start Over")
                visible: importer.phase === "ready" || importer.phase === "done" || importer.phase === "paused"
                onClicked: importer.reset()
            }
            Button {
                text: qsTr("Pause")
                visible: importer.phase === "running"
                onClicked: importer.pause()
            }
            Button {
                text: qsTr("Resume")
                highlighted: true
                visible: importer.phase === "paused"
                onClicked: importer.resume()
            }
            Button {
                text: qsTr("Import %n Item(s)", "", win.plan.total || 0)
                highlighted: enabled
                visible: importer.phase === "ready"
                enabled: (win.plan.total || 0) > 0
                onClicked: { importer.destination = destinationField.text; importer.start() }
            }
            Button {
                text: qsTr("Done")
                highlighted: true
                visible: importer.phase === "done"
                onClicked: win.close()
            }
        }
    }

    // Reachable from the tray while the app is locked: the lock screen covers this window too (SPEC §8).
    LockScreen {}
}
