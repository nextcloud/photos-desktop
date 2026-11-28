# SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
# SPDX-License-Identifier: GPL-2.0-or-later

# Per-OS services (SPEC §4.1 `platform`): tray and start at login (D3).
add_library(ncp_platform STATIC
    Tray.h Tray.cpp
    Autostart.h Autostart.cpp)
target_include_directories(ncp_platform PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(ncp_platform PUBLIC ncp_core Qt6::Widgets PRIVATE ncp_settings)
