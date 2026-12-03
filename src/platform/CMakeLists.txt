# SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
# SPDX-License-Identifier: GPL-2.0-or-later

# Operating-system integration (SPEC §3.2, §4.1 `platform`).

# Per-OS services: tray and start at login (D3); system authentication for the app lock (SPEC §8), native
# notifications (§8.6) and Linux desktop search (§8.6) (Discover).
add_library(ncp_platform STATIC
    Tray.h Tray.cpp
    Autostart.h Autostart.cpp
    PlatformAuth.h PlatformAuth.cpp
    DesktopNotifier.h DesktopNotifier.cpp)
# delight-a: wallpaper and lock screen, keeping the display awake, reduce motion (SPEC-2026-11-27 §8.8, Apple §16.8).
target_sources(ncp_platform PRIVATE AmbientDesktop.h AmbientDesktop.cpp)
# win-shell: the Windows share sheet's share target (MSIX, SPEC-2026-11-27 §8.4).
target_sources(ncp_platform PRIVATE ShellShareTarget.h ShellShareTarget.cpp)
target_include_directories(ncp_platform PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(ncp_platform PUBLIC ncp_core Qt6::Widgets PRIVATE ncp_settings)

if(APPLE)
    enable_language(OBJCXX)
    target_sources(ncp_platform PRIVATE macos/PlatformAuthMac.mm)
    set_source_files_properties(macos/PlatformAuthMac.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    target_link_libraries(ncp_platform PRIVATE "-framework Foundation" "-framework LocalAuthentication")
    # delight-a: desktop picture, display assertion, reduce motion
    target_sources(ncp_platform PRIVATE macos/AmbientDesktopMac.mm)
    set_source_files_properties(macos/AmbientDesktopMac.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    target_link_libraries(ncp_platform PRIVATE "-framework AppKit" "-framework IOKit")
endif()

if(WIN32)
    # C++/WinRT (Windows SDK) for Windows Hello; win-verify: wtsapi32 for noticing the locked session.
    target_link_libraries(ncp_platform PRIVATE windowsapp wtsapi32)
    if(MSVC)
        target_compile_options(ncp_platform PRIVATE /bigobj)
    endif()
endif()

# D-Bus parts are Linux-only; NCP_COMPILE_LINUX_DBUS builds them elsewhere too (to compile-check them on a Mac).
option(NCP_COMPILE_LINUX_DBUS "Build the Linux D-Bus integration on other systems too (compile check)" OFF)
if(TARGET Qt6::DBus AND (CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NCP_COMPILE_LINUX_DBUS))
    target_sources(ncp_platform PRIVATE
        linux/LinuxScreenLock.h linux/LinuxScreenLock.cpp
        linux/DesktopSearch.h linux/DesktopSearch.cpp
        # delight-a: Wallpaper, Inhibit and Settings portals
        linux/AmbientPortal.h linux/AmbientPortal.cpp)
    target_link_libraries(ncp_platform PUBLIC Qt6::DBus)
    target_compile_definitions(ncp_platform PUBLIC NCP_HAVE_LINUX_DBUS)
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    include(GNUInstallDirs)
    install(FILES ${PROJECT_SOURCE_DIR}/shell/com.nextcloud.photos.search-provider.ini
            DESTINATION ${CMAKE_INSTALL_DATADIR}/gnome-shell/search-providers)
    install(FILES ${PROJECT_SOURCE_DIR}/shell/com.nextcloud.photos-krunner.desktop
            DESTINATION ${CMAKE_INSTALL_DATADIR}/krunner/dbusplugins)
    configure_file(${PROJECT_SOURCE_DIR}/shell/com.nextcloud.photos.SearchProvider.service.in
                   ${CMAKE_CURRENT_BINARY_DIR}/com.nextcloud.photos.SearchProvider.service @ONLY)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/com.nextcloud.photos.SearchProvider.service
            DESTINATION ${CMAKE_INSTALL_DATADIR}/dbus-1/services)
endif()
