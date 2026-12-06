# SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
# SPDX-License-Identifier: GPL-2.0-or-later

qt_add_executable(nextcloud-photos WIN32 MACOSX_BUNDLE main.cpp)
if(WIN32)
    target_sources(nextcloud-photos PRIVATE nextcloud-photos.rc)
    # packaging: the version resource follows NCP_VERSION_STRING (numeric part; MSI and Explorer show it).
    string(REGEX MATCH "^([0-9]+)\\.([0-9]+)\\.([0-9]+)" _ncp_numeric "${NCP_VERSION_STRING}")
    set_source_files_properties(nextcloud-photos.rc PROPERTIES COMPILE_DEFINITIONS
        "NCP_RC_VERSION=${CMAKE_MATCH_1},${CMAKE_MATCH_2},${CMAKE_MATCH_3},0;NCP_RC_VERSION_TEXT=\"${NCP_VERSION_STRING}\"")
endif()
set_target_properties(nextcloud-photos PROPERTIES
    OUTPUT_NAME "nextcloud-photos"
    MACOSX_BUNDLE_GUI_IDENTIFIER com.nextcloud.photos.desktop
    MACOSX_BUNDLE_BUNDLE_NAME "Nextcloud Photos (Qt)"
    MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
    MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION})
# share-offline: the nextcloudphotos:// scheme (SPEC §4.8) in the Mac bundle. On Linux the scheme is in the desktop
# entry of feat/qt-upload (shell/linux/com.nextcloud.photos.desktop).
set_target_properties(nextcloud-photos PROPERTIES MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/Info.plist.in)
target_link_libraries(nextcloud-photos PRIVATE ncp_ui ncp_uiplugin Qt6::Widgets ncp_settings)
target_link_libraries(nextcloud-photos PRIVATE ncp_coreqml ncp_coreqmlplugin) # Nextcloud.Photos.Core: App, Uploads, Backup, …
target_link_libraries(nextcloud-photos PRIVATE ncp_platform) # tray and start at login (D3)
target_link_libraries(nextcloud-photos PRIVATE ncp_adwaita ncp_adwaitaplugin) # linux-polish: GNOME look's controls
install(TARGETS nextcloud-photos BUNDLE DESTINATION . RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})

# Translations (SPEC §9): English source strings; photos_en.ts holds only the English plural forms, the other
# languages come from Nextcloud's Transifex.
file(GLOB NCP_TS_FILES ${PROJECT_SOURCE_DIR}/i18n/photos_*.ts)
list(REMOVE_ITEM NCP_TS_FILES ${PROJECT_SOURCE_DIR}/i18n/photos_en.ts)
qt_add_translations(nextcloud-photos
    SOURCE_TARGETS ncp_ui ncp_core ncp_net ncp_domain nextcloud-photos ncp_backup ncp_platform ncp_edit ncp_media
    # The screen saver's target exists on Windows only; its strings are read from the source on every platform.
    SOURCES ${PROJECT_SOURCE_DIR}/src/screensaver/main.cpp
    TS_FILES ${NCP_TS_FILES}
    PLURALS_TS_FILE ${PROJECT_SOURCE_DIR}/i18n/photos_en.ts
    RESOURCE_PREFIX /i18n
    LUPDATE_OPTIONS -no-obsolete -locations none)
