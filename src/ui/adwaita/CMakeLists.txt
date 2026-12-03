# SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
# SPDX-License-Identifier: GPL-2.0-or-later

# linux-polish: the GNOME look's controls (SPEC §6.3). Not a full style: a few of Fusion's controls drawn the libadwaita
# way (buttons, header-bar buttons, switches, check and radio buttons, entries, drop-downs, dialogs, popover menus,
# tooltips, toggle groups, scales, overlay scroll bars, progress bars); everything else falls back to Fusion.
set(NCP_ADWAITA_QML
    AdwTokens.qml
    Button.qml
    ToolButton.qml
    Switch.qml
    CheckBox.qml
    RadioButton.qml
    TextField.qml
    ComboBox.qml
    Dialog.qml
    DialogButtonBox.qml
    Menu.qml
    MenuItem.qml
    MenuSeparator.qml
    ToolTip.qml
    TabBar.qml
    TabButton.qml
    Slider.qml
    ScrollBar.qml
    ProgressBar.qml
    ItemDelegate.qml
    CheckDelegate.qml
    Popup.qml)
set_source_files_properties(AdwTokens.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)

qt_add_library(ncp_adwaita STATIC)
qt_add_qml_module(ncp_adwaita
    URI Nextcloud.Photos.Adwaita
    OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/qml/Nextcloud/Photos/Adwaita
    VERSION 1.0
    QML_FILES ${NCP_ADWAITA_QML}
    IMPORTS QtQuick.Controls.Fusion
    NO_PLUGIN_OPTIONAL)
target_link_libraries(ncp_adwaita PRIVATE Qt6::Quick Qt6::QuickControls2)
