// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// Settings › Backup (SPEC §7.17.1–§7.17.2, §4.4; Apple §7.18.1 Mac setup): turn backup on, the account, the destination
/// in the timeline folders with its subfolders and names, the watched folders (the platform's folder dialog), what to
/// back up, when to pause, and running in the background.
ColumnLayout {
    id: pane
    spacing: 14

    Label {
        text: qsTr("Backup")
        font: Theme.headingFont
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: Theme.spacingXl
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 2
            Label { text: qsTr("Back up photos from this computer"); font: Theme.sectionFont }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: Theme.secondaryText
                font: Theme.smallFont
                text: qsTr("New photos and videos in the folders below are uploaded to your Nextcloud. Photos that are already there are skipped. Deleting a photo on this computer never deletes it on your Nextcloud.")
            }
            Label { // server-verify: policy disable_backup
                Layout.fillWidth: true
                visible: Backup.disabledByPolicy
                wrapMode: Text.Wrap
                font: Theme.smallFont
                text: qsTr("Your organisation has turned off backup on this computer.")
            }
        }
        Switch {
            checked: Backup.enabled
            enabled: !!App.session && !Backup.disabledByPolicy
            onToggled: Backup.setEnabled(checked)
            Accessible.name: qsTr("Back up photos from this computer")
        }
    }

    Label {
        textFormat: Text.PlainText
        Layout.fillWidth: true
        visible: Backup.enabled && Backup.phase === "confirm"
        wrapMode: Text.Wrap
        text: qsTr("Already on your server: %1 · Will upload: %2").arg(Backup.alreadyOnServer).arg(Backup.willUpload)
        font: Theme.sectionFont
        color: Theme.accentText // d8-quality: contrast of accent text
    }

    // Account
    Group {
        title: qsTr("Account")
        RowLayout {
            Layout.fillWidth: true
            Label {
                textFormat: Text.PlainText
                text: Backup.accountName.length > 0 ? Backup.accountName : (App.session ? App.session.displayName : "")
                Layout.fillWidth: true
                elide: Text.ElideRight
            }
            Button {
                visible: Backup.enabled && !Backup.accountShown
                text: qsTr("Use This Account")
                onClicked: Backup.setOption("useShownAccount", true)
            }
        }
    }

    // Destination
    Group {
        title: qsTr("Destination on your Nextcloud")
        GridLayout {
            columns: 2
            columnSpacing: Theme.spacingXl
            rowSpacing: Theme.spacingM
            Layout.fillWidth: true

            Label { text: qsTr("Folder"); color: Theme.secondaryText }
            // capture: the server folder browser instead of a typed path (SPEC §7.17.1, SPEC-2026-11-27 §8.4).
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.spacingM
                Icon { iconId: "folder"; size: 18; color: Theme.accent }
                Label {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    text: Backup.folder
                    elide: Text.ElideMiddle
                }
                Button {
                    text: qsTr("Change…")
                    enabled: !!App.session && Backup.accountShown
                    onClicked: {
                        destinationPicker.startPath = Backup.folder
                        destinationPicker.open()
                    }
                }
            }

            Item { Layout.preferredWidth: 1; Layout.preferredHeight: 1; visible: !Backup.folderInTimeline }
            RowLayout {
                visible: !Backup.folderInTimeline
                Layout.fillWidth: true
                Label {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    font: Theme.smallFont
                    color: Theme.warning
                    text: qsTr("This folder is not one of your timeline folders (%1), so backed-up photos would not show up in your library.").arg(Backup.timelineFolders.join(", "))
                }
                Button {
                    text: qsTr("Change Timeline Folders…")
                    onClicked: Backup.addTimelineFolder()
                }
            }

            Label { text: qsTr("Subfolders"); color: Theme.secondaryText }
            ComboBox {
                Layout.fillWidth: true
                textRole: "text"
                valueRole: "value"
                model: [
                    //: How backed-up photos are sorted into subfolders: not at all
                    { value: "none", text: qsTr("None") },
                    //: How backed-up photos are sorted into subfolders: one folder per year
                    { value: "year", text: qsTr("Year") },
                    { value: "yearMonth", text: qsTr("Year and month") },
                    { value: "yearMonthDay", text: qsTr("Year, month and day") }
                ]
                Component.onCompleted: currentIndex = indexOfValue(Backup.subfolders)
                onActivated: Backup.setOption("subfolders", currentValue)
            }

            Label { text: qsTr("File names"); color: Theme.secondaryText }
            ComboBox {
                Layout.fillWidth: true
                textRole: "text"
                valueRole: "value"
                model: [
                    { value: "original", text: qsTr("Original names") },
                    { value: "filesApp", text: qsTr("Like the Nextcloud Files app") }
                ]
                Component.onCompleted: currentIndex = indexOfValue(Backup.naming)
                onActivated: Backup.setOption("naming", currentValue)
            }

            Item { Layout.preferredWidth: 1; Layout.preferredHeight: 1; visible: Backup.naming === "filesApp" }
            CheckBox {
                visible: Backup.naming === "filesApp"
                text: qsTr("Start names with “Photo” or “Video”")
                checked: Backup.typePrefix
                onToggled: Backup.setOption("typePrefix", checked)
            }

            //: Label before an example of a folder path
            Label { text: qsTr("Example"); color: Theme.secondaryText }
            Label {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                text: Backup.examplePath
                elide: Text.ElideMiddle
            }
        }
    }

    // Sources
    Group {
        title: qsTr("Folders on this computer")
        Repeater {
            model: Backup.sources
            delegate: RowLayout {
                id: rowDelegate
                required property var modelData
                Layout.fillWidth: true
                spacing: Theme.spacingM
                CheckBox {
                    checked: rowDelegate.modelData.enabled
                    onToggled: Backup.setSourceOption(rowDelegate.modelData.id, "enabled", checked)
                    Accessible.name: rowDelegate.modelData.label
                }
                ColumnLayout {
                    spacing: 0
                    Layout.fillWidth: true
                    Label { textFormat: Text.PlainText; text: rowDelegate.modelData.label; Layout.fillWidth: true; elide: Text.ElideRight }
                    Label {
                        textFormat: Text.PlainText
                        text: rowDelegate.modelData.exists ? rowDelegate.modelData.path : qsTr("%1 (not found)").arg(rowDelegate.modelData.path)
                        color: rowDelegate.modelData.exists ? Theme.secondaryText : Theme.danger
                        font: Theme.smallFont
                        Layout.fillWidth: true
                        elide: Text.ElideMiddle
                    }
                    CheckBox {
                        text: qsTr("Download online-only files to back them up")
                        checked: rowDelegate.modelData.allowOnlineOnly
                        font: Theme.smallFont
                        onToggled: Backup.setSourceOption(rowDelegate.modelData.id, "allowOnlineOnly", checked)
                    }
                    // capture: free up space (SPEC-2026-11-27 §8.1.6)
                    CheckBox {
                        text: qsTr("May be cleaned up (backed-up photos can be moved to the trash)")
                        checked: rowDelegate.modelData.mayCleanUp
                        font: Theme.smallFont
                        onToggled: Backup.setSourceOption(rowDelegate.modelData.id, "mayCleanUp", checked)
                    }
                }
                Button {
                    text: qsTr("Remove")
                    onClicked: Backup.removeSource(rowDelegate.modelData.id)
                }
            }
        }
        Label {
            visible: Backup.sources.length === 0
            text: qsTr("No folders yet.")
            color: Theme.secondaryText
        }
        Flow {
            Layout.fillWidth: true
            spacing: Theme.spacingM
            Button {
                text: qsTr("Add Folder…")
                onClicked: folderDialog.open()
            }
            Repeater {
                model: Backup.suggestedFolders.filter(f => !Backup.sources.some(s => s.path === f.path))
                delegate: Button {
                    required property var modelData
                    text: qsTr("Add “%1”").arg(modelData.label)
                    flat: true
                    onClicked: Backup.addSource(modelData.url)
                    ToolTip.visible: hovered
                    ToolTip.delay: 600
                    ToolTip.text: modelData.path
                }
            }
        }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: Theme.secondaryText
            font: Theme.smallFont
            text: qsTr("Subfolders are included. Hidden and temporary files, and folders the Nextcloud desktop client syncs, are left out.")
        }
    }

    // What
    Group {
        title: qsTr("What to back up")
        CheckBox { text: qsTr("Photos"); checked: Backup.photos; onToggled: Backup.setOption("photos", checked) }
        CheckBox { text: qsTr("Videos"); checked: Backup.videos; onToggled: Backup.setOption("videos", checked) }
        CheckBox {
            text: qsTr("Upload sidecar files (.xmp, .aae) next to their photo")
            checked: Backup.uploadSidecars
            onToggled: Backup.setOption("uploadSidecars", checked)
        }
        // capture: backup you can see (SPEC §7.17.5)
        CheckBox {
            text: qsTr("Show photos that are not backed up yet in the Library")
            checked: Backup.showInLibrary
            onToggled: Backup.setOption("showInLibrary", checked)
        }
        Label {
            visible: !Backup.hasExiv2
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: Theme.secondaryText
            font: Theme.smallFont
            text: qsTr("This build reads capture times from file names and modification times only.")
        }
    }

    // When
    Group {
        title: qsTr("When to pause")
        CheckBox {
            text: qsTr("On metered connections")
            checked: Backup.pauseOnMetered
            onToggled: Backup.setOption("pauseOnMetered", checked)
        }
        CheckBox {
            text: qsTr("On battery")
            checked: Backup.pauseOnBattery
            onToggled: Backup.setOption("pauseOnBattery", checked)
        }
    }

    // Background
    Group {
        title: qsTr("In the background")
        CheckBox {
            text: qsTr("Keep running in the background when the window is closed")
            checked: Backup.keepRunning
            onToggled: Backup.setOption("keepRunning", checked)
        }
        CheckBox {
            text: Theme.isWindows ? qsTr("Start when you sign in to Windows") : qsTr("Start at login")
            checked: Backup.startAtLogin
            onToggled: Backup.setOption("startAtLogin", checked)
        }
    }

    CaptureFolderPicker {
        id: destinationPicker
        parent: Overlay.overlay
        title: qsTr("Back Up To")
        acceptText: qsTr("Back Up Here")
        timelineFolders: Backup.timelineFolders
        onChosen: path => Backup.setOption("folder", path)
    }

    FolderDialog {
        id: folderDialog
        title: qsTr("Choose a Folder to Back Up")
        onAccepted: Backup.addSource(selectedFolder)
    }

    component Group: ColumnLayout {
        property string title
        Layout.fillWidth: true
        spacing: Theme.spacingS
        enabled: Backup.enabled || title === qsTr("Account")
        opacity: enabled ? 1 : 0.55
        Label {
            textFormat: Text.PlainText
            text: parent.title
            font: Theme.sectionFont
            Layout.topMargin: Theme.spacingS
        }
    }
}
