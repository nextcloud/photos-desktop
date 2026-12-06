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
# Discover: the app PIN hash (SPEC §8).
target_sources(ncp_core PRIVATE PinHash.h PinHash.cpp)
# leftovers: what a quit would interrupt (uploads, backup, imports), asked before quitting.
target_sources(ncp_core PRIVATE QuitGuard.h QuitGuard.cpp)
target_link_libraries(ncp_core PUBLIC ncp_media Qt6::Gui Qt6::Concurrent PRIVATE ncp_settings)
# Editing (D5)
target_link_libraries(ncp_core PUBLIC ncp_edit)
# Development and test overrides from the environment: NCP_POLICY_FILE, NCP_DEV_SECRETS and NCP_UPDATE_URL (a feed on
# http://localhost, used by the Windows CI to try the installer path end to end). On by default in debug builds and in
# builds with the unit tests, which need them; release packages are built with NCP_DEV_OVERRIDES=OFF, so a variable in
# the environment can't lift an organisation's policy, move app passwords out of the keychain or change the update feed.
if(CMAKE_BUILD_TYPE STREQUAL "Debug" OR NCP_BUILD_TESTS)
    set(_ncp_dev_overrides_default ON)
else()
    set(_ncp_dev_overrides_default OFF)
endif()
option(NCP_DEV_OVERRIDES "Honour NCP_POLICY_FILE, NCP_DEV_SECRETS and NCP_UPDATE_URL (development, tests, CI)" ${_ncp_dev_overrides_default})
if(NCP_DEV_OVERRIDES)
    target_compile_definitions(ncp_core PRIVATE NCP_DEV_OVERRIDES)
elseif(NOT Qt6Keychain_FOUND)
    # Without QtKeychain, Secrets.cpp keeps app passwords in a plain file (dev-secrets.json). That is for development
    # only: a build without the development overrides is a release package and must never have the file store.
    message(FATAL_ERROR "QtKeychain was not found. A build with NCP_DEV_OVERRIDES=OFF (a release package) needs it: "
        "app passwords must be kept in the system keychain. Install QtKeychain (Qt 6 build), or configure a "
        "development build with -DNCP_DEV_OVERRIDES=ON.")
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

# photographer: culling, similar photos, Insights, external editors (SPEC-2026-11-27 §7.1 rows §15.2, §15.5, §16.5).
target_sources(ncp_core PRIVATE
    CullService.h CullService.cpp
    SimilarService.h SimilarService.cpp
    InsightsService.h InsightsService.cpp
    CullEditors.h CullEditors.cpp)
# capture: the Upload dialog's requests (SPEC-2026-11-27 §8.4).
target_sources(ncp_core PRIVATE CaptureUploadRouter.h CaptureUploadRouter.cpp)
# capture: photos not backed up yet in the Library (SPEC §7.17.5).
target_sources(ncp_core PRIVATE CaptureLocalLayer.h CaptureLocalLayer.cpp)
# packaging: updater for MSI and AppImage builds (SPEC §2). The feed URL and its Ed25519 public key (base64) are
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
target_sources(ncp_core PRIVATE UpdateLogic.h UpdateLogic.cpp UpdateSignature.h UpdateSignature.cpp Updates.h Updates.cpp)
target_compile_definitions(ncp_core PRIVATE NCP_UPDATE_FEED_URL="${NCP_UPDATE_FEED_URL}" NCP_UPDATE_PUBLIC_KEY="${NCP_UPDATE_PUBLIC_KEY}")
target_link_libraries(ncp_core PUBLIC Qt6::Network)
# delight-b: the sticker book and the manual cut-out (Apple §15.8.2).
target_sources(ncp_core PRIVATE StickerBook.h StickerBook.cpp)
# create-finish: smart albums shared through the user's files (Apple §16.4).
target_sources(ncp_core PRIVATE SmartAlbumSync.h SmartAlbumSync.cpp)
target_sources(ncp_core PRIVATE SmartOfflineManager.h SmartOfflineManager.cpp) # memory-perf: smart offline (Apple §15.8.1)
# win-shell: the local viewer's Live Photo pairs, lossless rotation and "Show in Library" (SPEC-2026-11-27 §8.5); batching of
# uploads from Explorer and the single-instance start (SPEC-2026-11-27 §8.4).
target_sources(ncp_core PRIVATE
    LocalViewLive.h LocalViewLive.cpp
    LocalViewRotate.h LocalViewRotate.cpp
    LocalViewLibrary.h LocalViewLibrary.cpp
    ShellUploadBatcher.h ShellUploadBatcher.cpp
    ShellInstance.h ShellInstance.cpp)
# ui-cpp: services that were inside view models (Rename…, folder rules, Add from Phone, Clean up).
target_sources(ncp_core PRIVATE BatchRenameService.h BatchRenameService.cpp
    FolderRuleRunner.h FolderRuleRunner.cpp
    PhoneUploadService.h PhoneUploadService.cpp
    CleanupScan.h CleanupScan.cpp)
# leftovers: the notifications list and the notify_push socket (were in ui/NotificationCenter); notify_push when Qt
# WebSockets is there.
target_sources(ncp_core PRIVATE NotificationWatcher.h NotificationWatcher.cpp)
if(TARGET Qt6::WebSockets)
    target_link_libraries(ncp_core PRIVATE Qt6::WebSockets)
    target_compile_definitions(ncp_core PRIVATE NCP_HAVE_WEBSOCKETS)
endif()
# leftovers: the travel globe's map tiles and the opt-in country lookup (were in ui/GlobeModel).
target_sources(ncp_core PRIVATE MapServices.h MapServices.cpp)
# The QML module Nextcloud.Photos.Core (ui/coreqml) registers classes of this library as foreign types: the QML type
# registrar reads them from the metatypes.
qt_extract_metatypes(ncp_core)
