# SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
# SPDX-License-Identifier: GPL-2.0-or-later

set(NCP_QML_FILES
    qml/Main.qml
    # The main window's parts and the singletons through which other files reach them (qml-structure).
    qml/AppCommands.qml
    qml/SelectionState.qml
    qml/Overlays.qml
    qml/AppWindowParts.qml
    qml/Commands.qml
    qml/AppWindow.qml
    qml/Navigator.qml
    qml/Notifier.qml
    qml/IconAction.qml
    qml/IconButton.qml
    qml/IconToolButton.qml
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
    qml/LoginLinkDialog.qml
    qml/Viewer.qml
    qml/ViewerButton.qml
    # The photo stage the four viewers share (viewer-stage), its buttons, and its automation command.
    qml/ViewerStage.qml
    qml/StageButton.qml
    qml/ViewerStages.js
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
# The automation commands (screenshots, UI smoke tests): the registry, and the command tables that are loaded only when
# automation is on.
list(APPEND NCP_QML_FILES qml/AutomationRegistry.qml qml/Automation.qml qml/OverlaysAutomation.qml)
set_source_files_properties(qml/AutomationRegistry.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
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
    # Discover (memories, search, smart albums, command palette, app lock; SPEC §7.7, §7.12, §8, Apple §16.2).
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
    qml/ProtectedGate.qml
    qml/PrivacySettings.qml
    qml/DiscoverServices.qml
    # photographer: culling, compare, similar photos, Insights, external editors (SPEC-2026-11-27 §7.1 rows §15.2, §15.5, §16.5).
    qml/CullServices.qml
    qml/CullView.qml
    qml/CullCompare.qml
    qml/CullLoupe.qml
    qml/CullMarkBadge.qml
    qml/CullHud.qml
    qml/CullRatingMenu.qml
    qml/CullFlagMenu.qml
    qml/CullEditMenu.qml
    qml/CullSimilarSection.qml
    qml/SimilarPage.qml
    qml/InsightsPage.qml
    qml/InsightsChart.qml
    # capture: upload dialog, server folder browser, backup in the Library, free up space, phones (SPEC-2026-11-27 §8.1–§8.4)
    qml/CaptureFolderPicker.qml
    qml/CaptureUploadDialog.qml
    qml/CaptureUploadSettings.qml
    qml/CaptureFreeUpDialog.qml)
# linux-polish: GNOME header bar (client-side decorations).
list(APPEND NCP_QML_FILES
    qml/CsdWindowControls.qml
    qml/CsdDragArea.qml
    qml/CsdWindowChrome.qml
    qml/CsdTitleBar.qml)
# delight-a: photo of the day, wallpaper, photo frame, add from phone, living covers, guest mode (SPEC-2026-11-27 §8.8, §8.9, Apple §16.8).
list(APPEND NCP_QML_FILES
    qml/AmbientServices.qml
    qml/AmbientSettingsPage.qml
    qml/AmbientCover.qml
    qml/PhotoOfDayCard.qml
    qml/FrameWindow.qml
    qml/PhoneUploadDialog.qml
    qml/GuestWindow.qml
    qml/GuestStartDialog.qml)
# organize: Import Library…, smart album builder, batch fixes, GPX geotagging, folder rules (Apple §15.7, §16.4).
list(APPEND NCP_QML_FILES
    qml/OrganizeServices.qml
    qml/LibraryImportWindow.qml
    qml/SmartAlbumBuilderDialog.qml
    qml/BatchRenameDialog.qml
    qml/BatchPlaceDialog.qml
    qml/GpxGeotagDialog.qml
    qml/FolderRulesSettings.qml)
# packaging: Settings › About with the update check, the "Update available" banner (SPEC §2).
list(APPEND NCP_QML_FILES qml/UpdatesAboutPage.qml qml/UpdatesBanner.qml)
# The first-run welcome of a new account.
list(APPEND NCP_QML_FILES qml/WelcomeDialog.qml)
# Films: memory films, export as video, year in review, through the years (SPEC-2026-11-27 §7.1).
list(APPEND NCP_QML_FILES
    qml/FilmPlayer.qml
    qml/FilmSegmentView.qml
    qml/FilmYearReviewPage.qml
    qml/FilmYearReviewCard.qml
    qml/FilmMemoriesRows.qml)
# delight-b: collages, postcards, stickers, then and now, travel globe, weekly prompts, family library (Apple §15.6,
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
# edit2: editor tools (masks, remove, RAW, Live, presets) and batch application of a preset (SPEC §7.15).
list(APPEND NCP_QML_FILES
    qml/EditMasksPanel.qml
    qml/EditRemovePanel.qml
    qml/EditRemoveOverlay.qml
    qml/EditRawPanel.qml
    qml/EditLivePanel.qml
    qml/EditPresetsPanel.qml
    qml/EditBatchDialog.qml)
# d8-quality: motion tokens and the viewer zoom (Apple §17), the cache settings (§18), the editable sidebar (§19), the
# accessibility audit and the performance probes (SPEC §9, §10).
list(APPEND NCP_QML_FILES
    qml/Motion.qml
    qml/MotionViewerZoom.qml
    qml/CacheSettingsSection.qml
    qml/SidebarEditDialog.qml)
list(APPEND NCP_QML_FILES qml/SidebarRowDrag.qml) # memory-perf: drag sidebar rows to reorder them (Apple §19.1)
list(APPEND NCP_QML_FILES qml/SmartOfflineSettings.qml) # memory-perf: smart offline (Apple §15.8.1)
# viewer: the filmstrip (viewer and culling view), the info panel's mini map, the location picker's map.
list(APPEND NCP_QML_FILES qml/Filmstrip.qml qml/PlaceMap.qml)
set(NCP_VIEWER_SOURCES PhotoFacts.h PhotoFacts.cpp)
set_source_files_properties(qml/Motion.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
set(NCP_D8_SOURCES
    CacheSettingsModel.h CacheSettingsModel.cpp
    SidebarLayoutModel.h SidebarLayoutModel.cpp
    PhotoGridAccessible.h PhotoGridAccessible.cpp
    AccessibilityAudit.h AccessibilityAudit.cpp
    PerfProbe.h PerfProbe.cpp
    SmartOfflineModel.h SmartOfflineModel.cpp) # memory-perf: smart offline (Apple §15.8.1)
set_source_files_properties(qml/Theme.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
set_source_files_properties(qml/Commands.qml qml/AppWindow.qml qml/Navigator.qml qml/Notifier.qml
    PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
foreach(file ${NCP_QML_FILES})
    get_filename_component(name ${file} NAME)
    set_source_files_properties(${file} PROPERTIES QT_RESOURCE_ALIAS ${name})
endforeach()

file(GLOB NCP_ICON_FILES ${PROJECT_SOURCE_DIR}/resources/icons/ui/*.svg)
# media-finish: bandwidth limits, own music and the GPU viewer for edited photos.
set(NCP_MEDIA_FINISH_SOURCES TransferLimits.h TransferLimits.cpp EditViewerGpu.h EditViewerGpu.cpp)
list(APPEND NCP_QML_FILES qml/TransferLimitsSettings.qml)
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
        SessionBound.h SessionBound.cpp
        MediaModel.h MediaModel.cpp AlbumModel.h AlbumModel.cpp PlaceModel.h PlaceModel.cpp
        PreviewUrl.h PreviewUrl.cpp
        PhotoGrid.h PhotoGrid.cpp PhotoGridBadges.h PhotoGridBadges.cpp
        PreviewProvider.h PreviewProvider.cpp
        # Manual upload, drag and drop, local viewer (feat/qt-upload)
        PhotoDrag.h PhotoDrag.cpp
        LocalViewerModel.h LocalViewerModel.cpp
        # Discover (map, people, tags, folders)
        MapClusterModel.h MapClusterModel.cpp TagModel.h TagModel.cpp PersonModel.h PersonModel.cpp
        FolderModel.h FolderModel.cpp LabelActions.h LabelActions.cpp MapSettings.h MapSettings.cpp DiscoverModelsShared.h
        # share-offline
        AlbumSharing.h AlbumSharing.cpp
        PublicAlbum.h PublicAlbum.cpp GuardedImageResponse.h
        LinkRouter.h LinkRouter.cpp
        EditorModel.h EditorModel.cpp EditorCanvas.h EditorCanvas.cpp
        # edit2: the long exposure of Live Photos, presets' thumbnails
        EditLiveFrames.h EditLiveFrames.cpp
        # core-finish: video, blurhash, diagnostics, trash, clean up, metadata editing
        VideoController.h VideoController.cpp
        BlurHashCache.h BlurHashCache.cpp
        DiagnosticsController.h DiagnosticsController.cpp
        TrashModel.h TrashModel.cpp
        MetadataEditor.h MetadataEditor.cpp
        CleanupModel.h CleanupModel.cpp
        SearchModel.h SearchModel.cpp MemoryModel.h MemoryModel.cpp SmartAlbumModel.h SmartAlbumModel.cpp
        CommandPaletteModel.h CommandPaletteModel.cpp VocabularyLoader.h VocabularyLoader.cpp SearchModelsShared.h
        AppLockController.h AppLockController.cpp
        NotificationCenter.h NotificationCenter.cpp
        DesktopSearchProvider.h DesktopSearchProvider.cpp
        # photographer: culling, similar photos, Insights, external editors, loupe analysis
        CullActions.h CullActions.cpp SimilarSearch.h SimilarSearch.cpp SimilarShotsModel.h SimilarShotsModel.cpp
        InsightsModel.h InsightsModel.cpp CullEditorsModel.h CullEditorsModel.cpp CullModelsShared.h
        CullAnalysis.h CullAnalysis.cpp
        # capture: the server folder browser (SPEC-2026-11-27 §8.4)
        CaptureFolderModel.h CaptureFolderModel.cpp
        # capture: thumbnails of cameras and phones over MTP/PTP (SPEC §7.18)
        MtpImageProvider.h MtpImageProvider.cpp
        # linux-polish: GNOME header bar (client-side decorations)
        CsdController.h CsdController.cpp
        # delight-a
        AmbientQueries.h AmbientQueries.cpp
        AmbientLook.h AmbientLook.cpp
        AmbientWallpaper.h AmbientWallpaper.cpp
        PhotoOfDayModel.h PhotoOfDayModel.cpp
        FrameSession.h FrameSession.cpp
        PhoneUploadController.h PhoneUploadController.cpp
        GuestModeController.h GuestModeController.cpp
        # organize: Import Library…, smart album builder, batch fixes, GPX geotagging, folder rules (Apple §15.7, §16.4)
        LibraryImportModel.h LibraryImportModel.cpp
        SmartAlbumBuilder.h SmartAlbumBuilder.cpp
        BatchFixes.h BatchFixes.cpp
        GpxGeotagModel.h GpxGeotagModel.cpp
        FolderRuleModel.h FolderRuleModel.cpp
        # Films: memory films, export as video, year in review, through the years (SPEC-2026-11-27 §7.1)
        FilmController.h FilmController.cpp
        FilmExporter.h FilmExporter.cpp
        FilmYearReview.h FilmYearReview.cpp
        ${NCP_DELIGHT_B_SOURCES} # delight-b
        ${NCP_MEDIA_FINISH_SOURCES} # media-finish
        ${NCP_D8_SOURCES} # d8-quality
        ${NCP_VIEWER_SOURCES} # viewer: the info panel's facts
    IMPORTS QtQuick QtQuick.Controls QtQuick.Layouts
    DEPENDENCIES Nextcloud.Photos.Core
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

# edit2: the GPU renderer of the editor's live preview (when Qt Shader Tools is there).
if(TARGET ncp_editgpu)
    target_link_libraries(ncp_ui PRIVATE ncp_editgpu)
endif()

# linux-polish: the GNOME look's libadwaita-style controls (a QML style that falls back to Fusion).
add_subdirectory(adwaita)
# The QML module Nextcloud.Photos.Core (App, Uploads, Backup, …), which the QML files of this module import.
add_subdirectory(coreqml)
target_link_libraries(ncp_ui PUBLIC ncp_coreqml)
# Films: Reduce Motion is read from the system's accessibility settings on the Mac; the video export writes with
# AVFoundation there (Qt's Darwin backend takes no frames from the app).
if(APPLE)
    enable_language(OBJCXX)
    target_link_libraries(ncp_ui PRIVATE "-framework CoreFoundation" "-framework Foundation" "-framework AVFoundation"
        "-framework CoreMedia" "-framework CoreVideo")
endif()
# create-finish: printing collages.
if(TARGET Qt6::PrintSupport)
    target_link_libraries(ncp_ui PRIVATE Qt6::PrintSupport)
    target_compile_definitions(ncp_ui PRIVATE NCP_HAVE_PRINTSUPPORT)
endif()
# delight-b: the 3D travel globe (QML only; the module is loaded at run time).
if(TARGET Qt6::Quick3D)
    target_compile_definitions(ncp_ui PRIVATE NCP_HAVE_QUICK3D)
endif()
# win-shell: photos dragged out as virtual files on Windows (FileGroupDescriptorW / FileContents, SPEC §6.4).
if(WIN32)
    target_sources(ncp_ui PRIVATE ShellWinDrag.h ShellWinDrag.cpp)
    target_link_libraries(ncp_ui PRIVATE shlwapi)
endif()
