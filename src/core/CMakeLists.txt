# SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
# SPDX-License-Identifier: GPL-2.0-or-later

add_library(ncp_core STATIC
    Secrets.h Secrets.cpp
    Session.h Session.cpp
    AppModel.h AppModel.cpp
    # Manual upload, local files (feat/qt-upload)
    LocalFiles.h LocalFiles.cpp
    ShellIntegration.h ShellIntegration.cpp
    Uploads.h Uploads.cpp
    # Discover (people, tags)
    Discover.h Discover.cpp)
# share-offline: offline albums, places and selections (SPEC §7.19).
target_sources(ncp_core PRIVATE OfflineFiles.h OfflineFiles.cpp)
# core-finish: diagnostics log, policies
target_sources(ncp_core PRIVATE Diagnostics.h Diagnostics.cpp Policy.h Policy.cpp)
# Discover: the app PIN hash (SPEC §10).
target_sources(ncp_core PRIVATE PinHash.h PinHash.cpp)
target_link_libraries(ncp_core PUBLIC ncp_media Qt6::Gui Qt6::Concurrent PRIVATE ncp_settings)
# Editing (D5)
target_link_libraries(ncp_core PUBLIC ncp_edit)
# NCP_POLICY_FILE and NCP_DEV_SECRETS are honoured in debug builds and in builds with the unit tests only (the release
# packages are built with NCP_BUILD_TESTS=OFF): a variable in the environment must not lift an organisation's policy or
# move app passwords out of the keychain.
if(NCP_BUILD_TESTS)
    target_compile_definitions(ncp_core PRIVATE NCP_TEST_OVERRIDES)
endif()
if(Qt6Keychain_FOUND)
    target_link_libraries(ncp_core PRIVATE Qt6Keychain::Qt6Keychain)
    target_compile_definitions(ncp_core PRIVATE NCP_HAVE_QTKEYCHAIN)
endif()
# Manual upload, local viewer: EXIF of local files; the file-manager scripts installed from Settings (feat/qt-upload)
qt_add_resources(ncp_core ncp_shell
    PREFIX /shell
    BASE ${PROJECT_SOURCE_DIR}/shell/linux
    FILES
        "${PROJECT_SOURCE_DIR}/shell/linux/nautilus/Upload to Nextcloud Photos"
        ${PROJECT_SOURCE_DIR}/shell/linux/dolphin/com.nextcloud.photos.desktop)
if(EXIV2_FOUND)
    target_link_libraries(ncp_core PRIVATE PkgConfig::EXIV2)
    target_compile_definitions(ncp_core PRIVATE NCP_HAVE_EXIV2)
endif()

# Backup and device import (D3).
target_sources(ncp_core PRIVATE BackupModel.h BackupModel.cpp)
target_link_libraries(ncp_core PUBLIC ncp_backup)

# photographer: culling, similar photos, Insights, external editors (SPEC §7.1 rows §15.2, §15.5, §16.5).
target_sources(ncp_core PRIVATE
    CullService.h CullService.cpp
    SimilarService.h SimilarService.cpp
    InsightsService.h InsightsService.cpp
    CullEditors.h CullEditors.cpp)
# capture: the Upload dialog's requests (SPEC §8.4).
target_sources(ncp_core PRIVATE CaptureUploadRouter.h CaptureUploadRouter.cpp)
# capture: photos not backed up yet in the Library (SPEC §8.1.5).
target_sources(ncp_core PRIVATE CaptureLocalLayer.h CaptureLocalLayer.cpp)
# packaging: updater for MSI and AppImage builds (SPEC §8.10). The feed URL and its Ed25519 public key (base64) are
# brand settings; without a feed URL the app reads GitHub's latest release and its signed manifest. Without a key the
# app never downloads an update, it only announces new versions (fails closed).
set(NCP_UPDATE_FEED_URL "" CACHE STRING "Signed update feed (empty: GitHub releases of nextcloud/photos-desktop)")
set(NCP_UPDATE_PUBLIC_KEY "" CACHE STRING "Base64 Ed25519 public key the update feed is signed with (empty: updates are only announced)")
if(NOT NCP_UPDATE_PUBLIC_KEY STREQUAL "" AND NOT NCP_UPDATE_PUBLIC_KEY MATCHES "^[A-Za-z0-9+/]+=?=?$")
    message(FATAL_ERROR "NCP_UPDATE_PUBLIC_KEY must be the base64 of the 32-byte Ed25519 public key")
endif()
if(NOT NCP_UPDATE_PUBLIC_KEY STREQUAL "")
    string(LENGTH "${NCP_UPDATE_PUBLIC_KEY}" _ncp_key_length)
    if(NOT _ncp_key_length EQUAL 44)
        message(FATAL_ERROR "NCP_UPDATE_PUBLIC_KEY must be the base64 of the 32-byte Ed25519 public key (44 characters)")
    endif()
endif()
# Development and test hooks of the updater: the NCP_UPDATE_URL environment variable (a feed on http://localhost, used
# by the Windows CI to try the installer path end to end). Never in release packages (release.yml sets it OFF).
if(CMAKE_BUILD_TYPE STREQUAL "Debug" OR NCP_BUILD_TESTS)
    set(_ncp_update_testing_default ON)
else()
    set(_ncp_update_testing_default OFF)
endif()
option(NCP_UPDATE_TESTING "Updater test hooks: honour NCP_UPDATE_URL and local http feeds (development, CI)" ${_ncp_update_testing_default})
target_sources(ncp_core PRIVATE UpdateLogic.h UpdateLogic.cpp UpdateSignature.h UpdateSignature.cpp Updates.h Updates.cpp)
target_compile_definitions(ncp_core PRIVATE NCP_UPDATE_FEED_URL="${NCP_UPDATE_FEED_URL}" NCP_UPDATE_PUBLIC_KEY="${NCP_UPDATE_PUBLIC_KEY}")
if(NCP_UPDATE_TESTING)
    target_compile_definitions(ncp_core PRIVATE NCP_UPDATE_TESTING)
endif()
target_link_libraries(ncp_core PUBLIC Qt6::Network)
# delight-b: the sticker book and the manual cut-out (SPEC §15.8.2).
target_sources(ncp_core PRIVATE StickerBook.h StickerBook.cpp)
# create-finish: smart albums shared through the user's files (SPEC §16.4).
target_sources(ncp_core PRIVATE SmartAlbumSync.h SmartAlbumSync.cpp)
target_sources(ncp_core PRIVATE SmartOfflineManager.h SmartOfflineManager.cpp) # memory-perf: smart offline (Apple §15.8.1)
# win-shell: the local viewer's Live Photo pairs, lossless rotation and "Show in Library" (SPEC §8.5); batching of
# uploads from Explorer and the single-instance start (SPEC §8.4).
target_sources(ncp_core PRIVATE
    LocalViewLive.h LocalViewLive.cpp
    LocalViewRotate.h LocalViewRotate.cpp
    LocalViewLibrary.h LocalViewLibrary.cpp
    ShellUploadBatcher.h ShellUploadBatcher.cpp
    ShellInstance.h ShellInstance.cpp)
