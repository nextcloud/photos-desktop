# SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
# SPDX-License-Identifier: GPL-2.0-or-later

# Package files (SPEC §14): the icon renderer used at build time (hicolor PNGs on Linux, MSIX logos in the release
# workflow) and, on Linux, the AppStream metainfo and the icons for `cmake --install`. The desktop entry is installed
# by shell/CMakeLists.txt.
qt_add_executable(ncp-render-icon tools/render-icon.cpp)
target_link_libraries(ncp-render-icon PRIVATE Qt6::Gui Qt6::Svg ncp_settings)
set_target_properties(ncp-render-icon PROPERTIES WIN32_EXECUTABLE OFF MACOSX_BUNDLE OFF)

if(UNIX AND NOT APPLE)
    include(GNUInstallDirs)
    set(NCP_APP_ICON ${PROJECT_SOURCE_DIR}/resources/icons/app-icon.svg)
    set(NCP_ICON_PNGS)
    foreach(size 16 22 24 32 48 64 128 256 512)
        set(png ${CMAKE_CURRENT_BINARY_DIR}/hicolor/${size}x${size}/apps/com.nextcloud.photos.png)
        add_custom_command(OUTPUT ${png}
            COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/hicolor/${size}x${size}/apps
            COMMAND ncp-render-icon ${NCP_APP_ICON} ${png} ${size}
            DEPENDS ncp-render-icon ${NCP_APP_ICON}
            COMMENT "Rendering the ${size}px app icon"
            VERBATIM)
        list(APPEND NCP_ICON_PNGS ${png})
        install(FILES ${png} DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/${size}x${size}/apps)
    endforeach()
    add_custom_target(ncp_icons ALL DEPENDS ${NCP_ICON_PNGS})
    install(FILES ${NCP_APP_ICON} DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps
            RENAME com.nextcloud.photos.svg)
    install(FILES linux/com.nextcloud.photos.metainfo.xml DESTINATION ${CMAKE_INSTALL_DATADIR}/metainfo)
endif()
