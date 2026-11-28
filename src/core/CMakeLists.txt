# SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
# SPDX-License-Identifier: GPL-2.0-or-later

add_library(ncp_core STATIC
    Secrets.h Secrets.cpp
    Session.h Session.cpp
    AppModel.h AppModel.cpp
    # Manual upload, local files (feat/qt-upload)
    LocalFiles.h LocalFiles.cpp
    Uploads.h Uploads.cpp)
target_link_libraries(ncp_core PUBLIC ncp_media Qt6::Gui Qt6::Concurrent PRIVATE ncp_settings)
if(Qt6Keychain_FOUND)
    target_link_libraries(ncp_core PRIVATE Qt6Keychain::Qt6Keychain)
    target_compile_definitions(ncp_core PRIVATE NCP_HAVE_QTKEYCHAIN)
endif()
# Manual upload, local viewer: EXIF of local files (feat/qt-upload)
if(EXIV2_FOUND)
    target_link_libraries(ncp_core PRIVATE PkgConfig::EXIV2)
    target_compile_definitions(ncp_core PRIVATE NCP_HAVE_EXIV2)
endif()
