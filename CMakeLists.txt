# SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
# SPDX-License-Identifier: GPL-2.0-or-later

cmake_minimum_required(VERSION 3.25)

project(NextcloudPhotos
    VERSION 0.1.0
    DESCRIPTION "Nextcloud Photos for Windows and Linux"
    HOMEPAGE_URL "https://github.com/nextcloud/photos-desktop"
    LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_AUTOMOC ON)

# SPEC §3.1: every warning in the app's own code is an error. Turn it off only for a local experiment.
option(NCP_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" ON)
option(NCP_BUILD_TESTS "Build the unit tests" ON)
# Release builds: QtKeychain, libheif, LibRaw and Exiv2 must be there (a missing one fails the configure step instead of
# switching a part of the app off silently). The `release-all-deps` preset turns it on.
option(NCP_REQUIRE_ALL_DEPS "Fail when QtKeychain, libheif, LibRaw or Exiv2 is missing" OFF)

# SPEC §3.1: Qt 6.10 is the minimum (what CI, the Flatpak runtime and the release builds use).
find_package(Qt6 6.10 REQUIRED COMPONENTS
    Core Gui Widgets Quick QuickControls2 Qml Network Concurrent Svg Multimedia Positioning Location Test QuickTest LinguistTools)
find_package(Qt6 6.10 QUIET COMPONENTS DBus Quick3D)
# Discover: notify_push (SPEC-2026-11-27 §5.5) when Qt WebSockets is there; polling otherwise.
find_package(Qt6 6.10 QUIET COMPONENTS WebSockets)
# create-finish: printing collages (QPrintDialog) when Qt Print Support is there.
find_package(Qt6 6.10 QUIET COMPONENTS PrintSupport)
qt_standard_project_setup(REQUIRES 6.8)
qt_policy(SET QTP0004 NEW)

find_package(SQLite3 REQUIRED)
# CMake 4.3 renamed the imported target; accept both.
if(NOT TARGET SQLite3::SQLite3 AND TARGET SQLite::SQLite3)
    add_library(SQLite3::SQLite3 ALIAS SQLite::SQLite3)
endif()
if(NCP_REQUIRE_ALL_DEPS)
    set(NCP_OPTIONAL_DEP REQUIRED)
else()
    set(NCP_OPTIONAL_DEP QUIET)
endif()
find_package(Qt6Keychain ${NCP_OPTIONAL_DEP})
find_package(PkgConfig ${NCP_OPTIONAL_DEP})
if(PkgConfig_FOUND)
    if(NCP_REQUIRE_ALL_DEPS)
        set(NCP_OPTIONAL_PC REQUIRED)
    endif()
    pkg_check_modules(LIBHEIF ${NCP_OPTIONAL_PC} IMPORTED_TARGET libheif)
    pkg_check_modules(LIBRAW ${NCP_OPTIONAL_PC} IMPORTED_TARGET libraw_r)
    pkg_check_modules(EXIV2 ${NCP_OPTIONAL_PC} IMPORTED_TARGET exiv2)
endif()

message(STATUS "QtKeychain: ${Qt6Keychain_FOUND}  libheif: ${LIBHEIF_FOUND}  LibRaw: ${LIBRAW_FOUND}  Exiv2: ${EXIV2_FOUND}")

# Common compile settings for all of the app's own targets.
add_library(ncp_settings INTERFACE)
if(MSVC)
    target_compile_options(ncp_settings INTERFACE /W4 /permissive- /utf-8 /Zc:__cplusplus)
    # win-verify: C4702 (unreachable code) comes from Qt's headers (qjsengine.h, qvariant.h, qmetatype.h) as the
    # optimiser inlines them; it is a code-generation warning that /external:W0 does not reach. Off, so that the app's
    # own warnings can be errors on Windows too.
    target_compile_options(ncp_settings INTERFACE /wd4702)
    if(NCP_WARNINGS_AS_ERRORS)
        target_compile_options(ncp_settings INTERFACE /WX)
    endif()
    target_compile_definitions(ncp_settings INTERFACE NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)
else()
    target_compile_options(ncp_settings INTERFACE -Wall -Wextra -Wpedantic -Wno-missing-field-initializers)
    if(NCP_WARNINGS_AS_ERRORS)
        target_compile_options(ncp_settings INTERFACE -Werror)
    endif()
endif()
# packaging: release builds pass the full version (SemVer, e.g. 0.2.0-beta.1) from the release workflow.
set(NCP_VERSION_STRING "${PROJECT_VERSION}" CACHE STRING "Version shown by the app and compared by the updater")
target_compile_definitions(ncp_settings INTERFACE NCP_VERSION="${NCP_VERSION_STRING}")
# Apple's linker warns when pkg-config hands it -lstdc++ next to the -lc++ clang adds (libraw, libgphoto2).
if(APPLE)
    include(CheckLinkerFlag)
    check_linker_flag(CXX "-Wl,-no_warn_duplicate_libraries" NCP_LD_NO_DUPLICATE_WARNING)
    if(NCP_LD_NO_DUPLICATE_WARNING)
        add_link_options("-Wl,-no_warn_duplicate_libraries")
    endif()
endif()

add_subdirectory(src)
# File-manager integration files (feat/qt-upload)
add_subdirectory(shell)
# Icons, metainfo and the icon renderer for the packages (feat/qt-packaging)
add_subdirectory(packaging)

if(NCP_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
