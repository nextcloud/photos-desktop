# SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
# SPDX-License-Identifier: GPL-2.0-or-later

# Libraries depend downwards only (SPEC §4.1): model ← domain ← net ← store ← media ← backup ← core ← platform ← ui ← app.

add_library(ncp_model STATIC model/Model.h model/Model.cpp)
target_include_directories(ncp_model PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(ncp_model PUBLIC Qt6::Core PRIVATE ncp_settings)

add_library(ncp_domain STATIC domain/Timeline.h domain/Timeline.cpp
    # Discover (map)
    domain/MapClusters.h domain/MapClusters.cpp)
# win-shell: what a drag of photos out of the app offers; Windows virtual files (SPEC §6.4).
target_sources(ncp_domain PRIVATE domain/ShellDragOut.h domain/ShellDragOut.cpp)
# File names from the server made safe for this computer (Export…).
target_sources(ncp_domain PRIVATE domain/LocalFileName.h domain/LocalFileName.cpp)
# share-offline: deep links (SPEC §4.8), album sharing rules (§7.6).
target_sources(ncp_domain PRIVATE domain/DeepLink.h domain/DeepLink.cpp domain/Sharing.h domain/Sharing.cpp)
# core-finish: log redaction, metadata edits, clean-up rules
target_sources(ncp_domain PRIVATE domain/Redaction.h domain/Redaction.cpp domain/MetadataEdit.h domain/MetadataEdit.cpp
    domain/Cleanup.h domain/Cleanup.cpp)
# Discover (memories, search, command palette, app lock rules; SPEC §7.7, §7.12, §8, Apple §16.2).
target_sources(ncp_domain PRIVATE
    domain/DateText.h domain/DateText.cpp
    domain/FuzzyMatch.h domain/FuzzyMatch.cpp
    domain/SearchFilter.h domain/SearchFilter.cpp
    domain/SearchDates.h domain/SearchDates.cpp
    domain/NaturalSearch.h domain/NaturalSearch.cpp
    domain/CommandPalette.h domain/CommandPalette.cpp
    domain/Memories.h domain/Memories.cpp
    domain/AppLockPolicy.h domain/AppLockPolicy.cpp)
# photographer: culling, loupe analysis, similar photos, Insights (SPEC-2026-11-27 §7.1 rows §15.2, §15.5, §16.5).
target_sources(ncp_domain PRIVATE
    domain/Culling.h domain/Culling.cpp
    domain/CullLoupe.h domain/CullLoupe.cpp
    domain/Similar.h domain/Similar.cpp
    domain/Insights.h domain/Insights.cpp)
# linux-polish: the GNOME header bar's window buttons.
target_sources(ncp_domain PRIVATE domain/HeaderBarLayout.h domain/HeaderBarLayout.cpp)
# delight-a: photo of the day, colour from the photo, rotation and key photos, the QR code of "Add from Phone" (SPEC-2026-11-27 §8.8,
# §8.9, §16.8).
target_sources(ncp_domain PRIVATE
    domain/PhotoOfDay.h domain/PhotoOfDay.cpp
    domain/AmbientPalette.h domain/AmbientPalette.cpp
    domain/AmbientRotation.h domain/AmbientRotation.cpp
    domain/AmbientKeyPhoto.h domain/AmbientKeyPhoto.cpp
    domain/PhoneUploadQr.h domain/PhoneUploadQr.cpp)
# organize: GPX geotagging, batch rename, smart album rules, folder rules (Apple §16.4).
target_sources(ncp_domain PRIVATE
    domain/GpxTrack.h domain/GpxTrack.cpp
    domain/BatchRename.h domain/BatchRename.cpp
    domain/SmartRule.h domain/SmartRule.cpp
    domain/FolderRule.h domain/FolderRule.cpp)
# Films: memory films, styles, scores, beat detection, year in review, through the years (SPEC-2026-11-27 §7.1, Apple §15.1, §16.6).
target_sources(ncp_domain PRIVATE
    domain/FilmCamera.h domain/FilmCamera.cpp
    domain/FilmTravel.h domain/FilmTravel.cpp
    domain/FilmPlan.h domain/FilmPlan.cpp
    domain/FilmStyle.h domain/FilmStyle.cpp
    domain/FilmScore.h domain/FilmScore.cpp
    domain/FilmBeat.h domain/FilmBeat.cpp
    domain/FilmYearReview.h domain/FilmYearReview.cpp
    domain/FilmThroughYears.h domain/FilmThroughYears.cpp)
# delight-b: then and now, travel globe, collages, postcards, stickers, weekly prompts, family library (Apple §15.6,
# §15.8.2, §15.8.3, §16.7).
target_sources(ncp_domain PRIVATE
    domain/GlobeGeo.h domain/GlobeGeo.cpp
    domain/GlobeTravel.h domain/GlobeTravel.cpp
    domain/ThenNow.h domain/ThenNow.cpp
    domain/CollageLayout.h domain/CollageLayout.cpp
    domain/PostcardRules.h domain/PostcardRules.cpp
    domain/StickerSubjects.h domain/StickerSubjects.cpp
    domain/PromptWeeks.h domain/PromptWeeks.cpp
    domain/FamilySuggestions.h domain/FamilySuggestions.cpp)
# create-finish: collage print pages, smart albums shared through the user's files (Apple §15.8.3, §16.4).
target_sources(ncp_domain PRIVATE
    domain/CollagePrint.h domain/CollagePrint.cpp
    domain/SmartAlbumList.h domain/SmartAlbumList.cpp)
# d8-quality: the importance-aware cache (SPEC §5.5, Apple §18.2), the editable sidebar (Apple §19.1).
target_sources(ncp_domain PRIVATE domain/CacheImportance.h domain/CacheImportance.cpp domain/SidebarLayout.h domain/SidebarLayout.cpp)
target_sources(ncp_domain PRIVATE domain/TileDecode.h domain/TileDecode.cpp # memory-perf: decodes at the tile size
    domain/SmartOffline.h domain/SmartOffline.cpp) # memory-perf: smart offline (Apple §15.8.1)
target_link_libraries(ncp_domain PUBLIC ncp_model Qt6::Core PRIVATE ncp_settings)

add_library(ncp_net STATIC
    net/Dav.h net/Dav.cpp
    net/Http.h net/Http.cpp
    net/Client.h net/Client.cpp
    net/PhotosApi.h net/PhotosApi.cpp
    net/SyncListing.h net/SyncListing.cpp # memory-perf: the targeted sync walk's listings
    net/Login.h net/Login.cpp
    # Manual upload (feat/qt-upload)
    net/Uploader.h net/Uploader.cpp
    # Discover (people, tags, folders)
    net/LabelsApi.h net/LabelsApi.cpp)
# share-offline: sharee search and public albums (SPEC §7.6).
target_sources(ncp_net PRIVATE net/Sharing.h net/Sharing.cpp)
# core-finish: trash bin
target_sources(ncp_net PRIVATE net/Trashbin.h net/Trashbin.cpp)
# Discover: notifications list and notify_push messages (SPEC-2026-11-27 §5.5).
target_sources(ncp_net PRIVATE net/Notifications.h net/Notifications.cpp)
# photographer: EXIF for Insights (SPEC-2026-11-27 §7.1 row §16.5).
target_sources(ncp_net PRIVATE net/InsightsApi.h net/InsightsApi.cpp)
# delight-a: the upload-only link of "Add from Phone" (SPEC-2026-11-27 §8.9).
target_sources(ncp_net PRIVATE net/PhoneUploadShare.h net/PhoneUploadShare.cpp)
# media-finish: upload and download bandwidth limits (SPEC §7.17.2).
target_sources(ncp_net PRIVATE net/Bandwidth.h net/Bandwidth.cpp)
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
# Discover: search chips, vocabulary, memory rows, smart albums (SPEC §7.7, §7.12).
target_sources(ncp_store PRIVATE store/SearchStore.h store/SearchStore.cpp)
# photographer: culling marks, similar-photo prints, Insights' EXIF facts (schema migration 6).
target_sources(ncp_store PRIVATE store/CullStore.h store/CullStore.cpp)
# organize: smart album rules, folder rules, library import journal (Apple §15.7, §16.4).
target_sources(ncp_store PRIVATE store/OrganizeStore.h store/OrganizeStore.cpp)
# delight-b: the family library's decisions and queries (Apple §16.7.2).
target_sources(ncp_store PRIVATE store/FamilyStore.h store/FamilyStore.cpp)
# create-finish: smart albums shared through the user's files, camera make/model for rules (schema migration 9).
target_sources(ncp_store PRIVATE store/SmartAlbumStore.h store/SmartAlbumStore.cpp)
# d8-quality: the importance-aware cache (Apple §18.2).
target_sources(ncp_store PRIVATE store/CacheImportanceStore.h store/CacheImportanceStore.cpp)
# memory-perf: the targeted sync walk (Apple §22.4.2), smart offline (Apple §15.8.1).
target_sources(ncp_store PRIVATE store/SyncFolderTree.h store/SyncFolderTree.cpp store/SmartOfflineStore.h store/SmartOfflineStore.cpp)
# The manual upload queue that survives a restart (schema migration 12).
target_sources(ncp_store PRIVATE store/UploadQueueStore.h store/UploadQueueStore.cpp)
# ui-cpp: the reader connections and the index queries the view models and core services ask for (were SQL in src/ui).
target_sources(ncp_store PRIVATE store/Readers.h store/Readers.cpp store/IndexQueries.h store/IndexQueries.cpp
    store/FilmQueries.h store/FilmQueries.cpp store/AmbientStore.h store/AmbientStore.cpp)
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
# Discover: the platform library (system authentication, notifications, Linux desktop search).
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/platform/CMakeLists.txt)
    add_subdirectory(platform)
endif()
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/ui/CMakeLists.txt)
    add_subdirectory(ui)
endif()
# delight-a: the Windows screen saver (SPEC-2026-11-27 §8.8); NCP_COMPILE_SCREENSAVER builds it elsewhere as a compile check.
option(NCP_COMPILE_SCREENSAVER "Build the Windows screen saver on other systems too (compile check)" OFF)
if(WIN32 OR NCP_COMPILE_SCREENSAVER)
    add_subdirectory(screensaver)
endif()
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/app/CMakeLists.txt)
    add_subdirectory(app)
endif()
