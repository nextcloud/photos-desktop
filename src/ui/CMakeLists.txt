# SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
# SPDX-License-Identifier: GPL-2.0-or-later

set(NCP_QML_FILES
    qml/Main.qml
    qml/Theme.qml
    qml/Icon.qml
    qml/AppMenuBar.qml
    qml/PrimaryMenu.qml
    qml/MainView.qml
    qml/Sidebar.qml
    qml/SidebarRow.qml
    qml/AccountRow.qml
    qml/PageHeader.qml
    qml/HeaderButton.qml
    qml/PhotoGridView.qml
    qml/LibraryPage.qml
    qml/CollectionPage.qml
    qml/AlbumsPage.qml
    qml/AlbumCard.qml
    qml/PlacesPage.qml
    qml/LoginPage.qml
    qml/Viewer.qml
    qml/ViewerButton.qml
    qml/InfoPanel.qml
    qml/MessageBanner.qml
    qml/NewAlbumDialog.qml
    qml/AboutDialog.qml
    qml/ShortcutsDialog.qml
    qml/SettingsWindow.qml
    # core-finish
    qml/AdvancedSettingsPage.qml
    qml/SelectableTile.qml
    qml/TrashPage.qml
    qml/MetadataDialogs.qml
    qml/CleanupPage.qml)
set_source_files_properties(qml/Theme.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
foreach(file ${NCP_QML_FILES})
    get_filename_component(name ${file} NAME)
    set_source_files_properties(${file} PROPERTIES QT_RESOURCE_ALIAS ${name})
endforeach()

file(GLOB NCP_ICON_FILES ${PROJECT_SOURCE_DIR}/resources/icons/ui/*.svg)
set(NCP_RESOURCES ${PROJECT_SOURCE_DIR}/resources/icons/app-icon.svg)
set_source_files_properties(${PROJECT_SOURCE_DIR}/resources/icons/app-icon.svg PROPERTIES QT_RESOURCE_ALIAS icons/app-icon.svg)
foreach(icon ${NCP_ICON_FILES})
    get_filename_component(name ${icon} NAME)
    set_source_files_properties(${icon} PROPERTIES QT_RESOURCE_ALIAS icons/${name})
    list(APPEND NCP_RESOURCES ${icon})
endforeach()

qt_add_library(ncp_ui STATIC)
qt_add_qml_module(ncp_ui
    URI Nextcloud.Photos
    OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/qml/Nextcloud/Photos
    VERSION 1.0
    QML_FILES ${NCP_QML_FILES}
    RESOURCES ${NCP_RESOURCES}
    SOURCES
        Models.h Models.cpp
        PhotoGrid.h PhotoGrid.cpp
        PreviewProvider.h PreviewProvider.cpp
        # core-finish: video, blurhash, diagnostics, trash, clean up, metadata editing
        VideoController.h VideoController.cpp
        BlurHashCache.h BlurHashCache.cpp
        DiagnosticsController.h DiagnosticsController.cpp
        TrashModel.h TrashModel.cpp
        MetadataEditor.h MetadataEditor.cpp
        CleanupModel.h CleanupModel.cpp
    IMPORTS QtQuick QtQuick.Controls QtQuick.Layouts
    NO_PLUGIN_OPTIONAL)
target_include_directories(ncp_ui PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(ncp_ui PUBLIC ncp_core Qt6::Quick Qt6::QuickControls2 Qt6::Multimedia PRIVATE ncp_settings)
