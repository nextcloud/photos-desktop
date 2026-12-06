// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick

/// A ViewerButton among a photo stage's controls (ViewerStage.qml): in the Tab order while the controls show, with
/// Return and Enter pressing it like Space. A click with the mouse leaves the focus with the viewer, so the viewer's
/// own keys (arrows, Escape, Space) are only a focused button's when the user tabbed to it; the arrows and Escape go
/// on to the viewer even then.
ViewerButton {
    id: button
    focusPolicy: Qt.TabFocus
    Keys.onReturnPressed: button.click()
    Keys.onEnterPressed: button.click()
}
