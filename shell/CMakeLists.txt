# SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
# SPDX-License-Identifier: GPL-2.0-or-later

# File-manager integration (SPEC-2026-11-27 §8.4): the launcher entry with its MIME types and "Upload" action, the Dolphin service
# menu. The Nautilus script is installed per user from Settings › File manager (Nautilus has no system folder for it).
if(UNIX AND NOT APPLE)
    include(GNUInstallDirs)
    install(FILES linux/com.nextcloud.photos.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
    install(PROGRAMS linux/dolphin/com.nextcloud.photos.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/kio/servicemenus)
    # linux-polish: the icon the launcher entry, notifications, the tray and the search providers name
    # (Icon=com.nextcloud.photos), and the AppStream data software centres show.
    install(FILES ${PROJECT_SOURCE_DIR}/resources/icons/app-icon.svg
            DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps RENAME com.nextcloud.photos.svg)
    install(FILES ${PROJECT_SOURCE_DIR}/packaging/linux/com.nextcloud.photos.metainfo.xml
            DESTINATION ${CMAKE_INSTALL_DATADIR}/metainfo)
endif()

# win-shell: the Explorer command handler (IExplorerCommand) of the MSIX's context menu (SPEC-2026-11-27 §8.4).
if(WIN32)
    add_subdirectory(windows)
endif()
