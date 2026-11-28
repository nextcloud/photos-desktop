# SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
# SPDX-License-Identifier: GPL-2.0-or-later

# Backup and device import (SPEC §8.1, §8.2): between media and core (§4.1).
add_library(ncp_backup STATIC
    BackupMatcher.h BackupMatcher.cpp
    BackupNaming.h BackupNaming.cpp
    BackupSettings.h BackupSettings.cpp
    BackupLedger.h BackupLedger.cpp
    LocalFiles.h LocalFiles.cpp
    BackupRemote.h BackupRemote.cpp
    BackupUploader.h BackupUploader.cpp
    BackupEngine.h BackupEngine.cpp
    FolderWatcher.h FolderWatcher.cpp
    SystemConditions.h SystemConditions.cpp
    DeviceImport.h DeviceImport.cpp)
target_include_directories(ncp_backup PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(ncp_backup PUBLIC ncp_media Qt6::Core Qt6::Gui Qt6::Network Qt6::Concurrent PRIVATE ncp_settings)
if(EXIV2_FOUND)
    target_link_libraries(ncp_backup PRIVATE PkgConfig::EXIV2)
    target_compile_definitions(ncp_backup PRIVATE NCP_HAVE_EXIV2)
endif()
if(APPLE)
    target_link_libraries(ncp_backup PRIVATE "-framework IOKit" "-framework CoreFoundation")
endif()

# organize: Import Library… (SPEC §15.7): Google Takeout, iCloud Photos exports, other folders; ZIP parts read in place
# with minizip (zlib's or minizip-ng's compatibility API, pkg-config `minizip`; optional).
target_sources(ncp_backup PRIVATE
    LibraryImportZip.h LibraryImportZip.cpp
    LibraryImportFiles.h LibraryImportFiles.cpp
    LibraryImportPlan.h LibraryImportPlan.cpp
    LibraryImportTakeout.h LibraryImportTakeout.cpp
    LibraryImportICloud.h LibraryImportICloud.cpp
    LibraryImportJob.h LibraryImportJob.cpp)
if(PkgConfig_FOUND)
    pkg_check_modules(MINIZIP IMPORTED_TARGET minizip)
endif()
message(STATUS "minizip (ZIP parts of library imports): ${MINIZIP_FOUND}")
if(MINIZIP_FOUND)
    target_link_libraries(ncp_backup PRIVATE PkgConfig::MINIZIP)
    target_compile_definitions(ncp_backup PRIVATE NCP_HAVE_MINIZIP)
endif()
