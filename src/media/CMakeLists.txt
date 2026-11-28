# SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
# SPDX-License-Identifier: GPL-2.0-or-later

add_library(ncp_media STATIC
    Decoders.h Decoders.cpp
    ImagePipeline.h ImagePipeline.cpp
    # core-finish: video streaming, WebP preview storage
    VideoStream.h VideoStream.cpp
    PreviewStorage.h PreviewStorage.cpp
    # Films: the score synthesiser and the frame renderer of the video export (SPEC §7.1)
    FilmScoreSynth.h FilmScoreSynth.cpp
    FilmFrameRenderer.h FilmFrameRenderer.cpp
    # d8-quality: decoded previews in memory and memory pressure (Apple §18.2.4)
    MemoryImageCache.h MemoryImageCache.cpp
    CacheMemoryPressure.h CacheMemoryPressure.cpp)
target_link_libraries(ncp_media PUBLIC ncp_store Qt6::Gui Qt6::Concurrent PRIVATE ncp_settings)
if(LIBHEIF_FOUND)
    target_link_libraries(ncp_media PRIVATE PkgConfig::LIBHEIF)
    target_compile_definitions(ncp_media PRIVATE NCP_HAVE_LIBHEIF)
endif()
if(LIBRAW_FOUND)
    target_link_libraries(ncp_media PRIVATE PkgConfig::LIBRAW)
    target_compile_definitions(ncp_media PRIVATE NCP_HAVE_LIBRAW)
endif()
