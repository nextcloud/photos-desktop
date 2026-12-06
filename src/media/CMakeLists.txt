# SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
# SPDX-License-Identifier: GPL-2.0-or-later

add_library(ncp_media STATIC
    Decoders.h Decoders.cpp
    ImagePipeline.h ImagePipeline.cpp
    # core-finish: video streaming, WebP preview storage
    VideoStream.h VideoStream.cpp
    PreviewStorage.h PreviewStorage.cpp
    # Films: the score synthesiser and the frame renderer of the video export (SPEC-2026-11-27 §7.1)
    FilmScoreSynth.h FilmScoreSynth.cpp
    FilmFrameRenderer.h FilmFrameRenderer.cpp
    # create-finish: collages as print-size PDFs, the then-and-now time-lapse as video frames (Apple §15.8.3, §15.6)
    CollagePdf.h CollagePdf.cpp
    ThenNowVideo.h ThenNowVideo.cpp
    # d8-quality: decoded previews in memory and memory pressure (Apple §18.2.4)
    MemoryImageCache.h MemoryImageCache.cpp
    CacheMemoryPressure.h CacheMemoryPressure.cpp)
target_link_libraries(ncp_media PUBLIC ncp_store Qt6::Gui Qt6::Concurrent PRIVATE ncp_settings)
# media-finish: poster frames of videos without a server preview (AVFoundation on the Mac, Qt Multimedia elsewhere).
target_sources(ncp_media PRIVATE VideoPoster.h VideoPoster.cpp)
# media-finish: own music and the videos' sound of memory films (Qt Multimedia's audio decoder on every platform).
target_sources(ncp_media PRIVATE FilmAudio.h FilmAudio.cpp)
target_sources(ncp_media PRIVATE MemoryTrim.h MemoryTrim.cpp) # memory-perf: allocator memory back after scrolling
# ui-cpp: the video export of films (was inside ui/FilmExporter.cpp); its header names Qt Multimedia's recorder.
target_sources(ncp_media PRIVATE FilmExportJob.h FilmExportJob.cpp)
target_link_libraries(ncp_media PUBLIC Qt6::Multimedia)
if(APPLE)
    enable_language(OBJCXX)
    target_sources(ncp_media PRIVATE macos/VideoPosterMac.mm)
    set_source_files_properties(macos/VideoPosterMac.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    # Films: the video export writes with AVFoundation on the Mac (Qt's Darwin backend takes no frames from the app),
    # and reads the clips' frames with it (Darwin gives a QVideoSink no frames).
    target_sources(ncp_media PRIVATE FilmAssetWriter.h macos/FilmAssetWriterMac.mm FilmClipReader.h macos/FilmClipReaderMac.mm)
    set_source_files_properties(macos/FilmAssetWriterMac.mm macos/FilmClipReaderMac.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    target_link_libraries(ncp_media PRIVATE "-framework CoreVideo")
    target_link_libraries(ncp_media PRIVATE "-framework Foundation" "-framework AVFoundation" "-framework CoreMedia"
        "-framework CoreGraphics" "-framework UniformTypeIdentifiers")
endif()
if(LIBHEIF_FOUND)
    target_link_libraries(ncp_media PRIVATE PkgConfig::LIBHEIF)
    target_compile_definitions(ncp_media PRIVATE NCP_HAVE_LIBHEIF)
endif()
if(LIBRAW_FOUND)
    target_link_libraries(ncp_media PRIVATE PkgConfig::LIBRAW)
    target_compile_definitions(ncp_media PRIVATE NCP_HAVE_LIBRAW)
endif()
