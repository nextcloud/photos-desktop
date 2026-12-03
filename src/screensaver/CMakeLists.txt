# SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
# SPDX-License-Identifier: GPL-2.0-or-later

# delight-a: the Windows screen saver (SPEC-2026-11-27 §8.8), NextcloudPhotos.scr next to the app. Built on Windows; elsewhere only
# with NCP_COMPILE_SCREENSAVER=ON (a compile check of its portable parts).
qt_add_executable(NextcloudPhotos-scr WIN32 main.cpp)
set_target_properties(NextcloudPhotos-scr PROPERTIES OUTPUT_NAME "NextcloudPhotos")
if(WIN32)
    set_target_properties(NextcloudPhotos-scr PROPERTIES SUFFIX ".scr")
endif()
target_link_libraries(NextcloudPhotos-scr PRIVATE ncp_media Qt6::Widgets ncp_settings)
if(WIN32)
    install(TARGETS NextcloudPhotos-scr RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()
