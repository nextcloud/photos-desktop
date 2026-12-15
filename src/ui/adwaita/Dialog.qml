// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// linux-polish: a libadwaita dialog: a floating card with 14 px corners and a soft shadow, the title centred and bold,
// the page dimmed behind it, a short scale-in.

import QtQuick
import QtQuick.Templates as T
import QtQuick.Effects

T.Dialog {
    id: control

    implicitWidth: Math.max(implicitBackgroundWidth + leftInset + rightInset,
                            implicitContentWidth + leftPadding + rightPadding,
                            implicitHeaderWidth,
                            implicitFooterWidth)
    implicitHeight: Math.max(implicitBackgroundHeight + topInset + bottomInset,
                             implicitContentHeight + topPadding + bottomPadding
                             + (implicitHeaderHeight > 0 ? implicitHeaderHeight + spacing : 0)
                             + (implicitFooterHeight > 0 ? implicitFooterHeight + spacing : 0))

    padding: 24
    topPadding: implicitHeaderHeight > 0 ? 6 : 24
    bottomPadding: implicitFooterHeight > 0 ? 6 : 24
    spacing: 6

    enter: Transition {
        NumberAnimation { property: "opacity"; from: 0; to: 1; duration: AdwTokens.fading(150); easing.type: Easing.OutCubic }
        NumberAnimation { property: "scale"; from: 0.94; to: 1; duration: AdwTokens.moving(200); easing.type: Easing.OutCubic }
    }
    exit: Transition {
        NumberAnimation { property: "opacity"; from: 1; to: 0; duration: AdwTokens.fading(120) }
    }

    background: Item {
        RectangularShadow {
            anchors.fill: parent
            offset.y: 2
            blur: 24
            radius: AdwTokens.dialogRadius
            color: AdwTokens.shadow
        }
        Rectangle {
            anchors.fill: parent
            radius: AdwTokens.dialogRadius
            color: AdwTokens.dialogBackground
            border.width: AdwTokens.dark ? 1 : 0
            border.color: Qt.rgba(1, 1, 1, 0.07)
        }
    }

    header: T.Label {
        text: control.title
        visible: text.length > 0 && parent?.parent === T.Overlay.overlay
        horizontalAlignment: Text.AlignHCenter
        elide: Label.ElideRight
        wrapMode: Text.Wrap
        maximumLineCount: 2
        font.bold: true
        font.pixelSize: Math.round(Application.font.pixelSize * 1.2)
        topPadding: 22
        bottomPadding: 6
        leftPadding: 24
        rightPadding: 24
        color: control.palette.windowText
    }

    footer: DialogButtonBox {
        visible: count > 0
    }

    T.Overlay.modal: Rectangle {
        color: Qt.rgba(0, 0, 0, AdwTokens.dark ? 0.45 : 0.25)
        Behavior on opacity { NumberAnimation { duration: AdwTokens.fading(150) } }
    }

    T.Overlay.modeless: Rectangle {
        color: "transparent"
    }
}
