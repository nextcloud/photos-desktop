# SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
# SPDX-License-Identifier: GPL-2.0-or-later

# The QML module Nextcloud.Photos.Core: the objects of `core` that main.cpp creates (App, Uploads, Backup, Updates, …),
# registered declaratively so that qmllint and the QML compiler know their properties. `core` itself stays free of
# Qt QML: CoreTypes.h names its classes as foreign types.
qt_add_library(ncp_coreqml STATIC)
qt_add_qml_module(ncp_coreqml
    URI Nextcloud.Photos.Core
    OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/qml/Nextcloud/Photos/Core
    VERSION 1.0
    SOURCES CoreTypes.h CoreTypes.cpp
    NO_PLUGIN_OPTIONAL)
target_include_directories(ncp_coreqml PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(ncp_coreqml PUBLIC ncp_core Qt6::Qml)
