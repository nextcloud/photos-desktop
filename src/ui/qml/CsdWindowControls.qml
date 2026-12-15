// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import Nextcloud.Photos

/// linux-polish: the window buttons of a GNOME header bar (close, minimise, maximise), as libadwaita draws them: a
/// symbolic icon on a small round disc. Which buttons, and on which side, comes from GNOME's setting (Csd).
Row {
    id: controls

    /// "close", "minimize", "maximize", in order.
    property var buttons: []
    /// Over photos (the viewer) the icons are white.
    property color color: Theme.text
    readonly property var targetWindow: Window.window
    readonly property bool maximized: !!targetWindow && targetWindow.visibility === Window.Maximized

    spacing: Theme.spacingS
    // d8-quality: as libadwaita's window buttons, not in the Tab order; the window manager's keys close (Ctrl+Q, Alt+F4),
    // minimise and maximise (Super+Up) the window.
    property string a11yKeyboardAlternative: qsTr("The window manager's keys (Alt+F4, Super+Up)")

    Repeater {
        model: controls.buttons
        delegate: AbstractButton {
            id: button
            required property string modelData
            implicitWidth: 28
            implicitHeight: 34
            hoverEnabled: true
            focusPolicy: Qt.NoFocus
            text: modelData === "close" ? qsTr("Close")
                  : modelData === "minimize" ? qsTr("Minimize")
                  : controls.maximized ? qsTr("Restore") : qsTr("Maximize")
            Accessible.name: text
            ToolTip.visible: hovered
            ToolTip.delay: 800
            ToolTip.text: text

            background: Item {}
            contentItem: Item {
                Rectangle {
                    anchors.centerIn: parent
                    width: 24
                    height: 24
                    radius: height / 2
                    color: Qt.rgba(controls.color.r, controls.color.g, controls.color.b,
                                   button.down ? 0.28 : button.hovered ? 0.15 : 0.1)
                    Behavior on color { ColorAnimation { duration: Motion.fast } }
                    Icon {
                        anchors.centerIn: parent
                        size: 16
                        color: controls.color
                        iconId: button.modelData === "close" ? "window-close"
                                : button.modelData === "minimize" ? "window-minimize"
                                : controls.maximized ? "window-restore" : "window-maximize"
                    }
                }
            }

            onClicked: {
                const w = controls.targetWindow
                if (!w)
                    return
                if (modelData === "close")
                    w.close()
                else if (modelData === "minimize")
                    w.showMinimized()
                else if (controls.maximized)
                    w.showNormal()
                else
                    w.showMaximized()
            }
        }
    }
}
