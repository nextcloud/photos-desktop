# SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
# SPDX-License-Identifier: GPL-2.0-or-later

function(ncp_add_test name)
    qt_add_executable(${name} ${name}.cpp)
    target_link_libraries(${name} PRIVATE ${ARGN} Qt6::Test ncp_settings)
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    # win-verify: console programs, so that their results reach ctest's output on Windows too.
    set_target_properties(${name} PROPERTIES WIN32_EXECUTABLE FALSE)
endfunction()

# Properties of every test registered in this file, applied when the file has been read (deferred, so new tests are
# simply added below and get them too).
# - A time limit for each test, so a hang ends the run with the test's name instead of the CI job's limit
#   (NCP_TEST_TIMEOUT, seconds; the asan preset raises it).
# - NCP_DEV_SECRETS=1: no test reads or writes the real keychain of the machine (builds with QtKeychain).
# - The tests with time budgets or timing windows never run next to another test (`ctest -j`): test_bandwidth measures
#   transfer rates on the wall clock, the others have budgets (CPU time of the thread, tests/ThreadCpuTimer.h) or wait
#   for short timers. Their label lets a run choose them (`ctest -L timing`) or leave them out (`-LE timing`).
set(NCP_TEST_TIMEOUT 600 CACHE STRING "Time limit of each unit test in seconds")
function(ncp_apply_test_properties)
    get_property(tests DIRECTORY PROPERTY TESTS)
    foreach(test IN LISTS tests)
        set_tests_properties(${test} PROPERTIES TIMEOUT ${NCP_TEST_TIMEOUT})
        set_property(TEST ${test} APPEND PROPERTY ENVIRONMENT "NCP_DEV_SECRETS=1")
    endforeach()
    foreach(test test_bandwidth test_perf test_store test_timeline test_cache test_cache_store test_discover
                 test_capture test_winshell)
        if(TEST ${test})
            set_tests_properties(${test} PROPERTIES RUN_SERIAL TRUE LABELS timing)
        endif()
    endforeach()
endfunction()
cmake_language(DEFER CALL ncp_apply_test_properties)

ncp_add_test(test_model ncp_net)
ncp_add_test(test_dav ncp_net)
ncp_add_test(test_timeline ncp_domain)
ncp_add_test(test_store ncp_store)
# Manual upload, local files, file-manager integration (feat/qt-upload)
ncp_add_test(test_upload ncp_core)
# The upload queue that survives a restart, folders read off the GUI thread.
ncp_add_test(test_upload_queue ncp_core)
# Discover (map, people, tags, folders)
ncp_add_test(test_discover ncp_store)
# Backup (D3)
ncp_add_test(test_backup ncp_backup)
# share-offline: deep links and sharing rules, sharee parsing, offline store and desktop-client journals.
ncp_add_test(test_deeplink ncp_domain)
ncp_add_test(test_offline ncp_store)
# Editing (D5)
ncp_add_test(test_edit ncp_edit)
ncp_add_test(test_editgolden ncp_edit) # edit2: golden renders from the Apple app (SPEC §7.15)
ncp_add_test(test_editpresets ncp_edit) # edit2: presets file, merge, built-ins
ncp_add_test(test_media ncp_media) # core-finish
if(LIBHEIF_FOUND)
    target_compile_definitions(test_media PRIVATE NCP_HAVE_LIBHEIF) # the HEIF decoder's tests
endif()
ncp_add_test(test_outbox ncp_store) # core-finish
ncp_add_test(test_offline_files ncp_core) # offline files against the in-process server
ncp_add_test(test_label_sync ncp_store) # tag memberships vs. the outbox
ncp_add_test(test_user_config ncp_core) # the Photos user config written back
ncp_add_test(test_diagnostics ncp_core) # core-finish
ncp_add_test(test_trashbin ncp_net) # core-finish
ncp_add_test(test_metadata ncp_domain) # core-finish
ncp_add_test(test_cleanup ncp_domain) # core-finish

# Discover (memories, search, command palette, app lock).
ncp_add_test(test_memories ncp_domain)
ncp_add_test(test_search ncp_domain)
ncp_add_test(test_applock ncp_core)
ncp_add_test(test_discover_store ncp_store)
ncp_add_test(test_notifications ncp_net)

# photographer: culling, loupe analysis, similar photos, Insights, their store.
ncp_add_test(test_cull ncp_domain)
ncp_add_test(test_cull_store ncp_store)
ncp_add_test(test_cull_editors ncp_core)
# capture: the one uploader (manual uploads and backup) against an in-process WebDAV server.
ncp_add_test(test_capture_upload ncp_backup)
# capture: backup in the Library, the Upload dialog's requests, free up space.
ncp_add_test(test_capture ncp_core)
ncp_add_test(test_capture_mtp ncp_backup) # capture: MTP/PTP through gphoto2's Directory Browse camera
# linux-polish: GNOME header bar button layout.
ncp_add_test(test_headerbar ncp_domain)
# delight-a: photo of the day, colour from the photo, rotation, key photos, QR codes, the phone upload share.
ncp_add_test(test_ambient ncp_net ncp_domain)
# organize: GPX, rename patterns, smart album rules, folder rules (Apple §16.4).
ncp_add_test(test_organize ncp_domain)
ncp_add_test(test_organize_store ncp_store) # organize
ncp_add_test(test_library_import ncp_backup) # organize: Import Library…
# packaging: updater (version comparison, package detection, feed parsing, Ed25519)
ncp_add_test(test_updates ncp_core)
# Films: memory films, styles, scores, beat detection, year in review, through the years (SPEC-2026-11-27 §7.1).
ncp_add_test(test_films ncp_domain)
ncp_add_test(test_film_media ncp_media)
# delight-b: then and now, travel, collages, stickers, postcards, prompts, family library.
ncp_add_test(test_thennow ncp_domain)
ncp_add_test(test_collage ncp_domain)
ncp_add_test(test_family ncp_store)
ncp_add_test(test_stickers ncp_core)
# create-finish: sticker packs, collage PDFs, the time-lapse video's frames, shared smart albums, camera rules.
ncp_add_test(test_create ncp_media)
ncp_add_test(test_create_store ncp_store)
ncp_add_test(test_cache ncp_domain) # d8-quality: importance-aware cache (Apple §18.2)
ncp_add_test(test_cache_store ncp_store) # d8-quality
ncp_add_test(test_sidebar ncp_domain) # d8-quality: the editable sidebar (Apple §19.1)
ncp_add_test(test_perf ncp_store) # d8-quality: §12 budgets on a synthetic 100 000-item library
# edit2: the GPU edit renderer against the CPU one (headless QRhi; skipped without a GPU API).
# QRhi's headers come with Qt's GuiPrivate module.
find_package(Qt6 QUIET COMPONENTS GuiPrivate)
if(TARGET ncp_editgpu AND TARGET Qt6::GuiPrivate)
    ncp_add_test(test_editgpu ncp_editgpu Qt6::GuiPrivate)
endif()
# edit2: the long exposure of Live Photos (Qt Multimedia; skipped without a video backend).
qt_add_executable(test_editlive test_editlive.cpp ${PROJECT_SOURCE_DIR}/src/ui/EditLiveFrames.cpp ${PROJECT_SOURCE_DIR}/src/ui/EditLiveFrames.h)
target_include_directories(test_editlive PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(test_editlive PRIVATE Qt6::Multimedia Qt6::Test)
set_target_properties(test_editlive PROPERTIES WIN32_EXECUTABLE FALSE) # win-verify: output reaches ctest
add_test(NAME test_editlive COMMAND test_editlive)
set_tests_properties(test_editlive PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
# testdata: on the Mac the motion is read with AVFoundation (FilmClipReader).
if(APPLE)
    enable_language(OBJCXX)
    target_sources(test_editlive PRIVATE ${PROJECT_SOURCE_DIR}/src/media/macos/FilmClipReaderMac.mm)
    set_source_files_properties(${PROJECT_SOURCE_DIR}/src/media/macos/FilmClipReaderMac.mm TARGET_DIRECTORY test_editlive
        PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    target_link_libraries(test_editlive PRIVATE Qt6::Concurrent "-framework Foundation" "-framework AVFoundation"
        "-framework CoreMedia" "-framework CoreVideo")
endif()
# media-finish: poster frames of videos, upload/download throttling.
ncp_add_test(test_poster ncp_media)
ncp_add_test(test_bandwidth ncp_net)
# Login and connection security: http consent, Login Flow URLs, policy schemes, redirects, 3xx, cookies, export names.
ncp_add_test(test_security ncp_core)
ncp_add_test(test_film_audio ncp_media ncp_domain) # media-finish
# memory-perf: previews decoded at the tile size.
ncp_add_test(test_tiledecode ncp_media ncp_domain)
ncp_add_test(test_sync_targeted ncp_store) # memory-perf: the targeted sync walk
ncp_add_test(test_sync_engine ncp_store) # the sync engine against the in-process server
ncp_add_test(test_smart_offline ncp_store ncp_domain) # memory-perf: smart offline
# win-shell: Explorer command lines, batched launches, single-instance start, drag out, the local viewer's Live pairs,
# rotation and "Show in Library" (SPEC-2026-11-27 §8.4, §8.5, SPEC §6.4).
ncp_add_test(test_winshell ncp_core)
target_include_directories(test_winshell PRIVATE ${PROJECT_SOURCE_DIR}/shell/windows)
# Start at login: AppImage and Flatpak entries (SPEC §4.4).
ncp_add_test(test_autostart ncp_platform)
# win-verify: Windows-only tests (skipped elsewhere): folder and device watching, registry policies, the platform layer
# (screen reader, memory, tray, Hello, wallpaper, lock screen), the screen saver; the video exports on every platform.
ncp_add_test(test_win_watch ncp_backup)
ncp_add_test(test_win_policy ncp_core)
ncp_add_test(test_win_platform ncp_ui ncp_platform)
if(WIN32)
    target_link_libraries(test_win_platform PRIVATE windowsapp) # C++/WinRT: the lock screen's picture
    if(MSVC)
        target_compile_options(test_win_platform PRIVATE /bigobj)
    endif()
endif()
ncp_add_test(test_win_screensaver ncp_store ncp_media)
if(TARGET NextcloudPhotos-scr)
    add_dependencies(test_win_screensaver NextcloudPhotos-scr)
    target_compile_definitions(test_win_screensaver PRIVATE NCP_SCREENSAVER_PATH="$<TARGET_FILE:NextcloudPhotos-scr>")
endif()
if(WIN32)
    # The notification area and real windows need the Windows platform plugin, not offscreen; so does Qt Quick's RHI
    # scene graph for the GPU editor's node (offscreen means the software renderer).
    set_tests_properties(test_win_platform test_win_screensaver PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=windows")
    if(TARGET test_editgpu)
        set_tests_properties(test_editgpu PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=windows")
    endif()
endif()
ncp_add_test(test_film_export ncp_ui)
# Database errors at the session's entry points, and the last-resort guard for exceptions that reach the event loop
# (app/GuardedApplication.h).
ncp_add_test(test_session_errors ncp_core)
ncp_add_test(test_app_guard ncp_store)
# ui-cpp: services and queries moved out of the view models (Rename…, folder rules).
ncp_add_test(test_organize_services ncp_core)
ncp_add_test(test_phone_upload ncp_core) # ui-cpp: Add from Phone's arrivals (the service was in the dialog's view model)
ncp_add_test(test_index_queries ncp_core) # ui-cpp: the queries the view models ask the store for (were SQL in src/ui)
ncp_add_test(test_edit_history ncp_edit) # ui-cpp: the editor's undo history (was inside ui/EditorModel)
ncp_add_test(test_ui_models ncp_ui) # ui-cpp: the grid models, the search model, the grid's badges
# leftovers: the blocking HTTP client against a scripted server: quitting ends waiting requests; Retry-After.
ncp_add_test(test_http ncp_net Qt6::Concurrent)
# leftovers: QML component tests (Qt Quick Test, SPEC §11.1): tests/qml/tst_*.qml run by tests/qml/main.cpp, which
# registers the app's QML singletons over objects of its own. Fusion on every platform, so sizes do not depend on the
# desktop's style.
qt_add_executable(test_qml_components qml/main.cpp)
target_link_libraries(test_qml_components PRIVATE ncp_ui ncp_uiplugin ncp_coreqml ncp_coreqmlplugin ncp_platform Qt6::QuickTest ncp_settings)
target_compile_definitions(test_qml_components PRIVATE QUICK_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/qml")
set_target_properties(test_qml_components PROPERTIES WIN32_EXECUTABLE FALSE)
add_test(NAME test_qml_components COMMAND test_qml_components)
set_tests_properties(test_qml_components PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_CONTROLS_STYLE=Fusion")
# theme-tokens: the same components in the KDE look (labelled header buttons, the look's colours and spacing).
add_test(NAME test_qml_components_kde COMMAND test_qml_components)
set_tests_properties(test_qml_components_kde PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_CONTROLS_STYLE=Fusion;NCP_LOOK=kde")
# leftovers: the built app as a child process against the in-process server: every route of the route table, the
# accessibility audit on the core pages, QML errors in its output, a prompt quit (SPEC §11.1). Never next to other
# tests (it starts a process per automation command and waits for a real app).
if(TARGET nextcloud-photos)
    ncp_add_test(test_app_routes ncp_net)
    add_dependencies(test_app_routes nextcloud-photos)
    target_compile_definitions(test_app_routes PRIVATE NCP_APP_PATH="$<TARGET_FILE:nextcloud-photos>"
        NCP_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
    set_tests_properties(test_app_routes PROPERTIES RUN_SERIAL TRUE LABELS ui)
endif()
# leftovers: the notifications list and the notify_push socket (core, were in the UI layer) against local servers.
ncp_add_test(test_notification_watcher ncp_core)
if(TARGET Qt6::WebSockets)
    target_link_libraries(test_notification_watcher PRIVATE Qt6::WebSockets)
    target_compile_definitions(test_notification_watcher PRIVATE NCP_TEST_WEBSOCKETS)
endif()
# leftovers: the travel globe's map tiles and country lookup (core, were in ui/GlobeModel) against a local server.
ncp_add_test(test_map_services ncp_core)
