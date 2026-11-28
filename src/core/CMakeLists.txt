# SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
# SPDX-License-Identifier: GPL-2.0-or-later

add_library(ncp_core STATIC
    Secrets.h Secrets.cpp
    Session.h Session.cpp
    AppModel.h AppModel.cpp)
# share-offline: offline albums, places and selections (SPEC §7.19).
target_sources(ncp_core PRIVATE OfflineFiles.h OfflineFiles.cpp)
target_link_libraries(ncp_core PUBLIC ncp_media Qt6::Gui Qt6::Concurrent PRIVATE ncp_settings)
if(Qt6Keychain_FOUND)
    target_link_libraries(ncp_core PRIVATE Qt6Keychain::Qt6Keychain)
    target_compile_definitions(ncp_core PRIVATE NCP_HAVE_QTKEYCHAIN)
endif()
