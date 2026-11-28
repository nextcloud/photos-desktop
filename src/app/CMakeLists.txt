# SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
# SPDX-License-Identifier: GPL-2.0-or-later

qt_add_executable(nextcloud-photos WIN32 MACOSX_BUNDLE main.cpp)
if(WIN32)
    target_sources(nextcloud-photos PRIVATE nextcloud-photos.rc)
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
target_link_libraries(nextcloud-photos PRIVATE ncp_platform) # tray and start at login (D3)
target_link_libraries(nextcloud-photos PRIVATE ncp_adwaita ncp_adwaitaplugin) # linux-polish: GNOME look's controls
install(TARGETS nextcloud-photos BUNDLE DESTINATION . RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})

# Translations (SPEC §11): English source strings; photos_en.ts holds only the English plural forms, the other
# languages come from Nextcloud's Transifex.
file(GLOB NCP_TS_FILES ${PROJECT_SOURCE_DIR}/i18n/photos_*.ts)
list(REMOVE_ITEM NCP_TS_FILES ${PROJECT_SOURCE_DIR}/i18n/photos_en.ts)
qt_add_translations(nextcloud-photos
    SOURCE_TARGETS ncp_ui ncp_core ncp_net ncp_domain nextcloud-photos ncp_backup ncp_platform
    TS_FILES ${NCP_TS_FILES}
    PLURALS_TS_FILE ${PROJECT_SOURCE_DIR}/i18n/photos_en.ts
    RESOURCE_PREFIX /i18n
    LUPDATE_OPTIONS -no-obsolete -locations none)
