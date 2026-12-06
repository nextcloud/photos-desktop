// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// linux-polish: libadwaita's progress bar: a thin rounded trough with the accent.

import QtQuick
import QtQuick.Templates as T

T.ProgressBar {
    id: control

    implicitWidth: Math.max(implicitBackgroundWidth + leftInset + rightInset,
                            implicitContentWidth + leftPadding + rightPadding)
    implicitHeight: Math.max(implicitBackgroundHeight + topInset + bottomInset,
                             implicitContentHeight + topPadding + bottomPadding)

    contentItem: Item {
        implicitWidth: 120
        implicitHeight: 6
        Rectangle {
            visible: !control.indeterminate
            width: control.visualPosition * parent.width
            height: parent.height
            radius: 3
            color: AdwTokens.accent
        }
        Rectangle {
            id: runner
            visible: control.indeterminate
            width: parent.width / 4
            height: parent.height
            radius: 3
            color: AdwTokens.accent
            XAnimator on x {
                running: control.indeterminate && control.visible
                from: 0
                to: runner.parent.width - runner.width
                duration: AdwTokens.busy
                loops: Animation.Infinite
                easing.type: Easing.InOutQuad
            }
        }
    }

    background: Rectangle {
        implicitWidth: 120
        implicitHeight: 6
        y: (control.height - height) / 2
        height: 6
        radius: 3
        color: AdwTokens.fg(0.15)
    }
}
