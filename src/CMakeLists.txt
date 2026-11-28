# SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
# SPDX-License-Identifier: GPL-2.0-or-later

# Libraries depend downwards only (SPEC §4.1): model ← domain ← net ← store ← media ← backup ← core ← platform ← ui ← app.

add_library(ncp_model STATIC model/Model.h model/Model.cpp)
target_include_directories(ncp_model PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(ncp_model PUBLIC Qt6::Core PRIVATE ncp_settings)

add_library(ncp_domain STATIC domain/Timeline.h domain/Timeline.cpp
    # core-finish: log redaction, clean-up rules
    domain/Redaction.h domain/Redaction.cpp
    domain/MetadataEdit.h domain/MetadataEdit.cpp
    domain/Cleanup.h domain/Cleanup.cpp)
target_link_libraries(ncp_domain PUBLIC ncp_model Qt6::Core PRIVATE ncp_settings)

add_library(ncp_net STATIC
    net/Dav.h net/Dav.cpp
    net/Http.h net/Http.cpp
    net/Client.h net/Client.cpp
    net/PhotosApi.h net/PhotosApi.cpp
    net/Login.h net/Login.cpp
    # core-finish: trash bin
    net/Trashbin.h net/Trashbin.cpp)
target_link_libraries(ncp_net PUBLIC ncp_model Qt6::Network PRIVATE ncp_settings)

add_library(ncp_store STATIC
    store/Sqlite.h store/Sqlite.cpp
    store/AccountStore.h store/AccountStore.cpp
    store/SyncEngine.h store/SyncEngine.cpp
    store/Outbox.h store/Outbox.cpp
    # core-finish: outbox parallelism
    store/OutboxScheduler.h store/OutboxScheduler.cpp)
target_link_libraries(ncp_store PUBLIC ncp_net ncp_domain SQLite3::SQLite3 PRIVATE ncp_settings)

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/media/CMakeLists.txt)
    add_subdirectory(media)
endif()
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/core/CMakeLists.txt)
    add_subdirectory(core)
endif()
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/ui/CMakeLists.txt)
    add_subdirectory(ui)
endif()
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/app/CMakeLists.txt)
    add_subdirectory(app)
endif()
