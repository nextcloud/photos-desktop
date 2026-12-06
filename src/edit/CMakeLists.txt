# SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
# SPDX-License-Identifier: GPL-2.0-or-later

# Edit recipes (SPEC §7.15, D5): the format, the CPU reference renderer, storage on the server and in the account
# database, and the per-account library that gives the grid and the viewer their edited renditions.
add_library(ncp_edit STATIC
    EditRecipe.h EditRecipe.cpp
    EditRenderer.h EditRenderer.cpp
    EditColor.h EditColor.cpp
    EditFittedData.h EditFittedData.cpp
    EditGpuPlan.h EditGpuPlan.cpp
    EditPresets.h EditPresets.cpp
    EditMaskProviders.h EditMaskProviders.cpp
    RecipeSync.h RecipeSync.cpp
    EditFiles.h EditFiles.cpp
    EditLibrary.h EditLibrary.cpp
    EditHistory.h EditHistory.cpp) # ui-cpp: the editor's undo history (was inside ui/EditorModel)
target_include_directories(ncp_edit PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(ncp_edit PUBLIC ncp_media Qt6::Gui Qt6::Concurrent PRIVATE ncp_settings)

# edit2: the GPU renderer for the live editor (SPEC §7.15): a scene-graph node with shaders compiled by Qt Shader Tools.
# Without Shader Tools the editor shows the CPU render.
find_package(Qt6 QUIET COMPONENTS ShaderTools)
if(Qt6ShaderTools_FOUND)
    add_library(ncp_editgpu STATIC EditGpuNode.h EditGpuNode.cpp)
    target_link_libraries(ncp_editgpu PUBLIC ncp_edit Qt6::Quick)
    target_compile_definitions(ncp_editgpu PUBLIC NCP_HAVE_EDIT_GPU)
    qt_add_shaders(ncp_editgpu "ncp_edit_shaders"
        PREFIX "/ncp/edit"
        BATCHABLE
        GLSL "300es,330"
        HLSL 50
        MSL 12
        FILES shaders/editgpu.vert shaders/editgpu.frag)
endif()
