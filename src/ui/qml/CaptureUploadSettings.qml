// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Nextcloud.Photos
import Nextcloud.Photos.Core

/// Settings › Uploads (SPEC-2026-11-27 §8.4): whether files from the file manager, "Send to", drops and the command line ask
/// where they go (the Upload dialog) or go straight to the folder used last.
ColumnLayout {
    id: pane
    spacing: Theme.spacingL

    Label {
        text: qsTr("Uploads")
        font: Theme.headingFont
    }
    CheckBox {
        text: qsTr("Upload without asking")
        checked: UploadRouter.uploadWithoutAsking
        onToggled: UploadRouter.uploadWithoutAsking = checked
    }
    Label {
        textFormat: Text.PlainText
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        color: Theme.secondaryText
        font: Theme.smallFont
        text: UploadRouter.uploadWithoutAsking
              ? qsTr("Photos you send from the file manager, drop on the window or upload from the command line go to your upload folder (%1) without a question.")
                .arg(App.session ? App.session.features.uploadFolder || "/Photos" : "/Photos")
              : qsTr("Photos you send from the file manager, drop on the window or upload from the command line first ask for the account, folder and album.")
    }
}
