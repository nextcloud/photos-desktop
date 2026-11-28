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
    # Manual upload, drag and drop, local viewer (feat/qt-upload)
    qml/UploadController.qml
    qml/UploadDropArea.qml
    qml/TransfersButton.qml
    qml/TransfersPopup.qml
    qml/LocalViewer.qml
    # Discover (map, people, tags, folders)
    qml/MapPage.qml
    qml/PlacesModeSwitch.qml
    qml/PeoplePage.qml
    qml/PersonPage.qml
    qml/FaceCover.qml
    qml/TagsPage.qml
    qml/TagsDialog.qml
    qml/FoldersPage.qml
    # Backup and device import (D3)
    qml/BackupPage.qml
    qml/BackupSettingsPage.qml
    qml/ImportWindow.qml)
# share-offline: album sharing, public albums, deep links, offline files (SPEC §7.6, §4.8, §7.19).
list(APPEND NCP_QML_FILES
    qml/AlbumShareDialog.qml
    qml/OpenPublicLinkDialog.qml
    qml/PublicAlbumWindow.qml
    qml/LinkHandler.qml
    qml/OfflineSettings.qml
    # Editing (D5)
    qml/Editor.qml
    qml/EditorSlider.qml
    qml/CropOverlay.qml
    qml/CurvesView.qml
    # core-finish
    qml/AdvancedSettingsPage.qml
    qml/SelectableTile.qml
    qml/TrashPage.qml
    qml/MetadataDialogs.qml
    qml/CleanupPage.qml
    # Discover (memories, search, smart albums, command palette, app lock; SPEC §7.7, §7.12, §10, §16.2).
    qml/MemoriesPage.qml
    qml/MemoryCard.qml
    qml/MemoriesStrip.qml
    qml/MemoryPage.qml
    qml/SearchPage.qml
    qml/SearchChip.qml
    qml/SmartAlbumPage.qml
    qml/CommandPalette.qml
    qml/LockScreen.qml
    qml/PinDialog.qml
    qml/ArchivePage.qml
    qml/PrivacySettings.qml
    qml/DiscoverServices.qml)
# delight-b: collages, postcards, stickers, then and now, travel globe, weekly prompts, family library (SPEC §15.6,
# §15.8.2, §15.8.3, §16.7).
list(APPEND NCP_QML_FILES
    qml/CollagePage.qml
    qml/PostcardPage.qml
    qml/StickerBookPage.qml
    qml/ThenNowPage.qml
    qml/GlobePage.qml
    qml/GlobeFlatMap.qml
    qml/PromptPage.qml
    qml/FamilyPage.qml)
# The 3D globe only when Qt Quick 3D is there (an optional component); the flat map otherwise.
if(TARGET Qt6::Quick3D)
    list(APPEND NCP_QML_FILES qml/GlobeView3D.qml)
endif()
set(NCP_DELIGHT_B_SOURCES
    CollageImageLoader.h CollageImageLoader.cpp
    CollageImageStore.h CollageImageStore.cpp
    CollageModel.h CollageModel.cpp
    PostcardRenderer.h PostcardRenderer.cpp
    PostcardMail.h PostcardMail.cpp
    PostcardModel.h PostcardModel.cpp
    StickerBookModel.h StickerBookModel.cpp
    ThenNowModel.h ThenNowModel.cpp
    GlobeModel.h GlobeModel.cpp
    PromptModel.h PromptModel.cpp
    FamilyModel.h FamilyModel.cpp)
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
        # Manual upload, drag and drop, local viewer (feat/qt-upload)
        PhotoDrag.h PhotoDrag.cpp
        LocalViewerModel.h LocalViewerModel.cpp
        # Discover (map, people, tags, folders)
        DiscoverModels.h DiscoverModels.cpp
        # share-offline
        AlbumSharing.h AlbumSharing.cpp
        PublicAlbum.h PublicAlbum.cpp
        LinkRouter.h LinkRouter.cpp
        EditorModel.h EditorModel.cpp
        # core-finish: video, blurhash, diagnostics, trash, clean up, metadata editing
        VideoController.h VideoController.cpp
        BlurHashCache.h BlurHashCache.cpp
        DiagnosticsController.h DiagnosticsController.cpp
        TrashModel.h TrashModel.cpp
        MetadataEditor.h MetadataEditor.cpp
        CleanupModel.h CleanupModel.cpp
        SearchModels.h SearchModels.cpp
        AppLockController.h AppLockController.cpp
        NotificationCenter.h NotificationCenter.cpp
        DesktopSearchProvider.h DesktopSearchProvider.cpp
        ${NCP_DELIGHT_B_SOURCES} # delight-b
    IMPORTS QtQuick QtQuick.Controls QtQuick.Layouts
    NO_PLUGIN_OPTIONAL)
target_include_directories(ncp_ui PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(ncp_ui PUBLIC ncp_core Qt6::Quick Qt6::QuickControls2 Qt6::Multimedia PRIVATE ncp_settings)
# Discover (map): Qt Location's Map with the OSM plugin.
target_link_libraries(ncp_ui PUBLIC Qt6::Location Qt6::Positioning)
# Discover: platform integration and notify_push.
target_link_libraries(ncp_ui PUBLIC ncp_platform)
if(TARGET Qt6::WebSockets)
    target_link_libraries(ncp_ui PRIVATE Qt6::WebSockets)
    target_compile_definitions(ncp_ui PRIVATE NCP_HAVE_WEBSOCKETS)
endif()
# delight-b: the 3D travel globe (QML only; the module is loaded at run time).
if(TARGET Qt6::Quick3D)
    target_compile_definitions(ncp_ui PRIVATE NCP_HAVE_QUICK3D)
endif()
