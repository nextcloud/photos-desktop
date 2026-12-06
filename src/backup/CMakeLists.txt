# SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
# SPDX-License-Identifier: GPL-2.0-or-later

# Backup and device import (SPEC §7.17, §7.18): between media and core (§4.1).
add_library(ncp_backup STATIC
    BackupMatcher.h BackupMatcher.cpp
    BackupNaming.h BackupNaming.cpp
    BackupSettings.h BackupSettings.cpp
    BackupLedger.h BackupLedger.cpp
    LocalFiles.h LocalFiles.cpp
    BackupRemote.h BackupRemote.cpp
    BackupEngine.h BackupEngine.cpp
    FolderWatcher.h FolderWatcher.cpp
    SystemConditions.h SystemConditions.cpp
    DeviceImport.h DeviceImport.cpp
    # capture: free up space (SPEC-2026-11-27 §8.1.6)
    CaptureFreeUp.h CaptureFreeUp.cpp
    # capture: native recursive folder watching (SPEC §7.17.1)
    WatchBackend.h WatchBackend.cpp
    WatchInotify.h WatchInotify.cpp
    WatchWindows.h WatchWindows.cpp)
target_include_directories(ncp_backup PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(ncp_backup PUBLIC ncp_media Qt6::Core Qt6::Gui Qt6::Network Qt6::Concurrent PRIVATE ncp_settings)
if(EXIV2_FOUND)
    target_link_libraries(ncp_backup PRIVATE PkgConfig::EXIV2)
    target_compile_definitions(ncp_backup PRIVATE NCP_HAVE_EXIV2)
endif()
if(APPLE)
    target_link_libraries(ncp_backup PRIVATE "-framework IOKit" "-framework CoreFoundation")
endif()

# capture: cameras and phones over MTP/PTP (SPEC §7.18): libgphoto2 where available (Linux, the Mac development
# build), Windows Portable Devices on Windows.
target_sources(ncp_backup PRIVATE MtpBackend.h MtpBackend.cpp MtpGphoto.h MtpGphoto.cpp MtpWpd.h MtpWpd.cpp)
if(PkgConfig_FOUND AND NOT WIN32)
    # NCP_REQUIRE_ALL_DEPS: required on Linux; the Mac development build takes it when it is there.
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        pkg_check_modules(GPHOTO2 ${NCP_OPTIONAL_PC} IMPORTED_TARGET libgphoto2)
    else()
        pkg_check_modules(GPHOTO2 IMPORTED_TARGET libgphoto2)
    endif()
endif()
if(GPHOTO2_FOUND)
    target_link_libraries(ncp_backup PRIVATE PkgConfig::GPHOTO2)
    target_compile_definitions(ncp_backup PUBLIC NCP_HAVE_GPHOTO2)
endif()
if(WIN32)
    target_link_libraries(ncp_backup PRIVATE PortableDeviceGuids ole32 oleaut32 propsys)
endif()

# capture: device notifications (SPEC §7.18): UDisks2 over D-Bus on Linux (NCP_COMPILE_LINUX_DBUS: compile check
# elsewhere), CM_Register_Notification on Windows.
target_sources(ncp_backup PRIVATE WatchDevices.h WatchDevices.cpp WatchWinDevices.h WatchWinDevices.cpp)
if(TARGET Qt6::DBus AND (CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NCP_COMPILE_LINUX_DBUS))
    target_sources(ncp_backup PRIVATE WatchUdisks2.h WatchUdisks2.cpp)
    target_link_libraries(ncp_backup PRIVATE Qt6::DBus)
    target_compile_definitions(ncp_backup PRIVATE NCP_HAVE_UDISKS2)
endif()
if(WIN32)
    target_link_libraries(ncp_backup PRIVATE cfgmgr32)
endif()

# organize: Import Library… (Apple §15.7): Google Takeout, iCloud Photos exports, other folders; ZIP parts read in place
# with minizip (zlib's or minizip-ng's compatibility API, pkg-config `minizip`; optional).
target_sources(ncp_backup PRIVATE
    LibraryImportZip.h LibraryImportZip.cpp
    LibraryImportFiles.h LibraryImportFiles.cpp
    LibraryImportPlan.h LibraryImportPlan.cpp
    LibraryImportTakeout.h LibraryImportTakeout.cpp
    LibraryImportICloud.h LibraryImportICloud.cpp
    LibraryImportJob.h LibraryImportJob.cpp)
if(PkgConfig_FOUND)
    pkg_check_modules(MINIZIP ${NCP_OPTIONAL_PC} IMPORTED_TARGET minizip) # required with NCP_REQUIRE_ALL_DEPS
endif()
message(STATUS "minizip (ZIP parts of library imports): ${MINIZIP_FOUND}")
if(MINIZIP_FOUND)
    target_link_libraries(ncp_backup PRIVATE PkgConfig::MINIZIP)
    target_compile_definitions(ncp_backup PRIVATE NCP_HAVE_MINIZIP)
endif()
