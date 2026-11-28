# SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
# SPDX-License-Identifier: GPL-2.0-or-later

# Libraries depend downwards only (SPEC §4.1): model ← domain ← net ← store ← media ← backup ← core ← platform ← ui ← app.

add_library(ncp_model STATIC model/Model.h model/Model.cpp)
target_include_directories(ncp_model PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(ncp_model PUBLIC Qt6::Core PRIVATE ncp_settings)

add_library(ncp_domain STATIC domain/Timeline.h domain/Timeline.cpp
    # Discover (map)
    domain/MapClusters.h domain/MapClusters.cpp)
# share-offline: deep links (SPEC §4.8), album sharing rules (§7.6).
target_sources(ncp_domain PRIVATE domain/DeepLink.h domain/DeepLink.cpp domain/Sharing.h domain/Sharing.cpp)
# core-finish: log redaction, metadata edits, clean-up rules
target_sources(ncp_domain PRIVATE domain/Redaction.h domain/Redaction.cpp domain/MetadataEdit.h domain/MetadataEdit.cpp
    domain/Cleanup.h domain/Cleanup.cpp)
target_link_libraries(ncp_domain PUBLIC ncp_model Qt6::Core PRIVATE ncp_settings)

add_library(ncp_net STATIC
    net/Dav.h net/Dav.cpp
    net/Http.h net/Http.cpp
    net/Client.h net/Client.cpp
    net/PhotosApi.h net/PhotosApi.cpp
    net/Login.h net/Login.cpp
    # Manual upload (feat/qt-upload)
    net/Uploader.h net/Uploader.cpp
    # Discover (people, tags, folders)
    net/LabelsApi.h net/LabelsApi.cpp)
# share-offline: sharee search and public albums (SPEC §7.6).
target_sources(ncp_net PRIVATE net/Sharing.h net/Sharing.cpp)
# core-finish: trash bin
target_sources(ncp_net PRIVATE net/Trashbin.h net/Trashbin.cpp)
target_link_libraries(ncp_net PUBLIC ncp_model Qt6::Network PRIVATE ncp_settings)

add_library(ncp_store STATIC
    store/Sqlite.h store/Sqlite.cpp
    store/AccountStore.h store/AccountStore.cpp
    store/SyncEngine.h store/SyncEngine.cpp
    store/Outbox.h store/Outbox.cpp
    # Discover (map, tags, people, folders)
    store/DiscoverStore.h store/DiscoverStore.cpp
    store/LabelSync.h store/LabelSync.cpp)
# share-offline: offline files (SPEC §7.19) and the desktop client's journals (§5.6).
target_sources(ncp_store PRIVATE store/OfflineStore.h store/OfflineStore.cpp store/DesktopClient.h store/DesktopClient.cpp)
# core-finish: outbox parallelism
target_sources(ncp_store PRIVATE store/OutboxScheduler.h store/OutboxScheduler.cpp)
target_link_libraries(ncp_store PUBLIC ncp_net ncp_domain SQLite3::SQLite3 PRIVATE ncp_settings)

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/media/CMakeLists.txt)
    add_subdirectory(media)
endif()
# Backup and device import (D3).
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/backup/CMakeLists.txt)
    add_subdirectory(backup)
endif()
# Editing (D5): recipes, renderer, recipe sync.
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/edit/CMakeLists.txt)
    add_subdirectory(edit)
endif()
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/core/CMakeLists.txt)
    add_subdirectory(core)
endif()
# Tray and start at login (D3).
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/platform/CMakeLists.txt)
    add_subdirectory(platform)
endif()
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/ui/CMakeLists.txt)
    add_subdirectory(ui)
endif()
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/app/CMakeLists.txt)
    add_subdirectory(app)
endif()
