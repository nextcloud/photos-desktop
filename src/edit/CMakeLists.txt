# SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
# SPDX-License-Identifier: GPL-2.0-or-later

# Edit recipes (SPEC §7.3, D5): the format, the CPU reference renderer, storage on the server and in the account
# database, and the per-account library that gives the grid and the viewer their edited renditions.
add_library(ncp_edit STATIC
    EditRecipe.h EditRecipe.cpp
    EditRenderer.h EditRenderer.cpp
    EditColor.h EditColor.cpp
    EditFittedData.h EditFittedData.cpp
    RecipeSync.h RecipeSync.cpp
    EditFiles.h EditFiles.cpp
    EditLibrary.h EditLibrary.cpp)
target_include_directories(ncp_edit PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(ncp_edit PUBLIC ncp_media Qt6::Gui Qt6::Concurrent PRIVATE ncp_settings)
