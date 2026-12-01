# Forza Motorsport 4 - native ShiftGlue host

cmake_minimum_required(VERSION 3.25)
project(fm4_static_recomp LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# SDL uses native Windows HID and XInput backends here; its optional libusb
# probe should not make a normal Windows build look like it lacks a dependency.
set(SDL_HIDAPI_LIBUSB OFF CACHE BOOL "Disable optional libusb HID backend on Windows" FORCE)

option(FM4_BUILD_TESTS "Add the fm4_unit_tests target (built only when asked for)" OFF)
option(FM4_TESTS_ONLY "Configure native tests without discs or generated game code" OFF)
if(FM4_TESTS_ONLY)
    set(FM4_BUILD_TESTS ON)
endif()

include(cmake/Fm4RexGlue.cmake)

# SQLite (public domain), for the HARDCORE options: they edit a copy of the game's database
# (Media\db\gamedb.slt) in memory before the game opens it. The official amalgamation,
# checked against sqlite.org's published SHA3-256.
include(FetchContent)
FetchContent_Declare(fm4_sqlite
    URL https://www.sqlite.org/2026/sqlite-amalgamation-3540100.zip
    URL_HASH SHA3_256=92281c86e2957f9b9305890f9ac04204caa7b677cc868dc326d942689df28e30
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(fm4_sqlite)
add_library(fm4_sqlite STATIC "${fm4_sqlite_SOURCE_DIR}/sqlite3.c")
target_include_directories(fm4_sqlite PUBLIC "${fm4_sqlite_SOURCE_DIR}")

# Monocypher 4.0.2 (CC0 / BSD 2-clause), for online play's encryption and signatures. The official release, checked
# against monocypher.org's published SHA-512.
FetchContent_Declare(fm4_monocypher
    URL https://monocypher.org/download/monocypher-4.0.2.tar.gz
    URL_HASH SHA512=bf275d4c53ff94af6cdc723a4e002e9f080f4d1436c86c76bb37870b34807f1d7b32331d8ff8a1aeb369e946f3769021e03e63efac25b82efc5abf54dc084714
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(fm4_monocypher)
add_library(fm4_monocypher STATIC "${fm4_monocypher_SOURCE_DIR}/src/monocypher.c"
                                  "${fm4_monocypher_SOURCE_DIR}/src/optional/monocypher-ed25519.c")
target_include_directories(fm4_monocypher PUBLIC "${fm4_monocypher_SOURCE_DIR}/src"
                                                 "${fm4_monocypher_SOURCE_DIR}/src/optional")
# Used on one thread at startup; no extensions.
target_compile_definitions(fm4_sqlite PRIVATE SQLITE_THREADSAFE=0 SQLITE_OMIT_LOAD_EXTENSION
    SQLITE_DEFAULT_MEMSTATUS=0 SQLITE_DQS=0)

option(FM4_REQUIRE_TEMPORAL_UPSCALERS "Require the FSR 2/3 provider and staged runtime" OFF)
if(FM4_REQUIRE_TEMPORAL_UPSCALERS AND APPLE)
    if(NOT REXGLUE_FFX_API_INCLUDE_DIR OR NOT REXGLUE_FFX_API_LOADER OR NOT REXGLUE_FIDELITYFX_RUNTIME)
        message(FATAL_ERROR "The Mac launcher requires the FidelityFX API headers, FSR provider and runtime. "
            "Check the SDK configure log for failed header downloads.")
    endif()
endif()

set(FM4_HOST_SOURCES
    src/main.cpp
    src/built_in_defaults.cpp
    src/tool_mode.cpp
    src/disc2_install.cpp
    src/dlc_licenses.cpp
    src/game_hooks.cpp
    src/main_menu.cpp
    src/audio_gain.cpp
    src/custom_music.cpp
    src/mixer_options.cpp
    src/narrator_mute.cpp
    src/quick_race_laps.cpp
    src/quick_restart.cpp
    src/custom_decals.cpp
    src/custom_decals_install.cpp
    src/hardcore.cpp
    src/track_signage.cpp
    src/track_signage_runtime.cpp
    src/track_textures.cpp
    src/car_dirt.cpp
    src/code_image_check.cpp
    src/shadow_map.cpp
    src/file_open_log.cpp
    src/game_language.cpp
    src/string_log.cpp
    src/scripted_input.cpp
    src/shader_cache/cache_writer.cpp
    src/shader_cache/disc_shaders.cpp
    src/config/host_config.cpp
    src/input/bc3_encoder.cpp
    src/input/controller_layout.cpp
    src/input/controls.cpp
    src/input/input_context.cpp
    src/input/keyboard_ramp.cpp
    src/input/wheel_taps.cpp
    src/input/menu_hit.cpp
    src/input/autovista_mouse.cpp
    src/input/pointer_cursor.cpp
    src/input/pointer_cursor_win.cpp
    src/ui/prompt_highlight.cpp
    src/menu_mouse.cpp
    src/input/keycap.cpp
    src/input/prompt_strings.cpp
    src/input/prompt_swap.cpp
    src/ui/controls_page.cpp
    src/ui/gameplay_page.cpp
    src/ui/folder_dialog.cpp
    src/ui/signage_page.cpp
    src/online_play.cpp
    src/online/friend_notes.cpp
    src/online/dht_client.cpp
    src/online/board.cpp
    src/online/thumbnail.cpp
    src/online/presence_service.cpp
    src/online/meeting_points.cpp
    src/online/turn10_standin.cpp
    src/online/turn10_scores.cpp
    src/online/turn10_storefront.cpp
    src/online/turn10_auctions.cpp
    src/online/turn10_clubs.cpp
    src/online/turn10_messages.cpp
    src/online/turn10_blobs.cpp
    src/online/key_store.cpp
    src/online/doorbell.cpp
    src/ui/online_page.cpp
    src/ui/graphics_page.cpp
    src/ui/hostui/glyph_atlas.cpp
    src/ui/hostui/host_ui.cpp
    src/ui/hostui/menu.cpp
    src/ui/hostui/ui_archive.cpp
    src/ui/hostui/ui_fonts.cpp
    src/ui/hostui/vector_font.cpp
    src/ui/hostui/xds_texture.cpp
)

if(NOT FM4_TESTS_ONLY)
if(WIN32)
    add_executable(fm4_static_recomp WIN32
        ${FM4_HOST_SOURCES}
        # Merged into the linker's manifest: the UTF-8 code page.
        src/fm4_static_recomp.manifest
        src/fm4_static_recomp.rc
    )
    fm4_static_recomp_attach_rexglue(fm4_static_recomp)
    target_link_libraries(fm4_static_recomp PRIVATE bcrypt d3d12 dxgi rex::gpu-fh1 renderdoc)
    target_link_libraries(fm4_static_recomp PRIVATE shell32 fm4_sqlite fm4_monocypher iphlpapi ws2_32 crypt32)
else()
    add_executable(fm4_static_recomp
        ${FM4_HOST_SOURCES}
    )
    fm4_static_recomp_attach_rexglue(fm4_static_recomp)
    target_link_libraries(fm4_static_recomp PRIVATE rex::gpu-fh1 fm4_sqlite fm4_monocypher)
endif()

endif() # NOT FM4_TESTS_ONLY

if(FM4_BUILD_TESTS)
    if(NOT TARGET Catch2::Catch2WithMain)
        add_subdirectory("${REXSDK_DIR}/thirdparty/catch2" catch2 EXCLUDE_FROM_ALL)
    endif()
    add_executable(fm4_unit_tests EXCLUDE_FROM_ALL
        tests/audio_gain_test.cpp
        tests/music_state_test.cpp
        tests/custom_decals_test.cpp
        tests/controls_test.cpp
        tests/dlc_licenses_test.cpp
        tests/keyboard_ramp_test.cpp
        tests/wheel_taps_test.cpp
        tests/menu_hit_test.cpp
        tests/autovista_mouse_test.cpp
        tests/pointer_cursor_test.cpp
        tests/input_context_test.cpp
        tests/bc3_encoder_test.cpp
        tests/track_textures_test.cpp
        tests/keycap_test.cpp
        tests/prompt_swap_test.cpp
        tests/prompt_strings_test.cpp
        tests/car_dirt_test.cpp
        tests/code_image_check_test.cpp
        tests/shadow_map_test.cpp
        tests/file_open_log_test.cpp
        tests/game_language_test.cpp
        tests/string_log_test.cpp
        tests/string_tables_test.cpp
        tests/ui_fonts_test.cpp
        tests/graphics_page_test.cpp
        tests/guest_frame_stats_test.cpp
        tests/controls_page_test.cpp
        tests/controller_layout_test.cpp
        tests/mixer_options_test.cpp
        tests/narrator_mute_test.cpp
        tests/gameplay_page_test.cpp
        tests/quick_restart_test.cpp
        tests/menu_test.cpp
        tests/hardcore_test.cpp
        tests/track_signage_test.cpp
        tests/signage_page_test.cpp
        tests/online_play_test.cpp
        tests/online_friends_test.cpp
        tests/online_fuzz_test.cpp
        tests/online_fuzz_more_test.cpp
        src/car_dirt.cpp
        src/audio_gain.cpp
        src/dlc_licenses.cpp
        src/code_image_check.cpp
        src/shadow_map.cpp
        src/file_open_log.cpp
        src/mixer_options.cpp
        src/narrator_mute.cpp
        src/quick_race_laps.cpp
        src/quick_restart.cpp
        src/custom_decals.cpp
        src/hardcore.cpp
        src/track_signage.cpp
        src/track_signage_runtime.cpp
        src/track_textures.cpp
        src/game_language.cpp
        src/string_log.cpp
        src/config/host_config.cpp
        src/input/bc3_encoder.cpp
        src/input/controller_layout.cpp
        src/input/controls.cpp
        src/input/keyboard_ramp.cpp
        src/input/wheel_taps.cpp
        src/input/menu_hit.cpp
        src/input/autovista_mouse.cpp
        src/input/pointer_cursor.cpp
        src/input/input_context.cpp
        src/input/keycap.cpp
        src/input/prompt_swap.cpp
        src/input/prompt_strings.cpp
        src/ui/hostui/ui_archive.cpp
        src/ui/hostui/ui_fonts.cpp
        src/ui/hostui/vector_font.cpp
        src/ui/hostui/menu.cpp
        src/ui/controls_page.cpp
        src/ui/gameplay_page.cpp
        src/ui/signage_page.cpp
        src/online_play.cpp
        src/online/friend_notes.cpp
        src/online/dht_client.cpp
        src/online/board.cpp
        src/online/thumbnail.cpp
        src/online/presence_service.cpp
        src/online/meeting_points.cpp
        src/online/turn10_standin.cpp
        src/online/turn10_scores.cpp
        src/online/turn10_storefront.cpp
        src/online/turn10_auctions.cpp
        src/online/turn10_clubs.cpp
        src/online/turn10_messages.cpp
        src/online/turn10_blobs.cpp
        src/online/key_store.cpp
        src/online/doorbell.cpp
        src/ui/online_page.cpp
        src/ui/graphics_page.cpp
    )
    # Away from the game's staged runtime, which is only as new as the last game build;
    # run with rexglue-artifacts on PATH.
    set_target_properties(fm4_unit_tests PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/fm4-tests")
    target_include_directories(fm4_unit_tests PRIVATE src)
    target_compile_definitions(fm4_unit_tests PRIVATE
        FM4_TEST_GAME_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/../extracted/fm4"
        FM4_TEST_STRINGS="${CMAKE_CURRENT_SOURCE_DIR}/../frontend-settings/data/raw/strings/EN.tsv")
    if(WIN32)
        target_link_libraries(fm4_unit_tests PRIVATE Catch2::Catch2WithMain rexruntime bcrypt)
        target_link_libraries(fm4_unit_tests PRIVATE shell32 fm4_sqlite fm4_monocypher iphlpapi ws2_32 crypt32)
    else()
        target_link_libraries(fm4_unit_tests PRIVATE Catch2::Catch2WithMain rexruntime fm4_sqlite fm4_monocypher)
    endif()
endif()

if(NOT FM4_TESTS_ONLY)
fm4_static_recomp_add_generated_module(
    fm4_static_recomp_SpeechFacade_default speech
    "${FM4_STATIC_RECOMP_SPEECH_GENERATED_SOURCES}")
fm4_static_recomp_add_generated_module(
    fm4_static_recomp_XMediaFacade_default xmedia
    "${FM4_STATIC_RECOMP_XMEDIA_GENERATED_SOURCES}")

endif()

# Explicit GPU check; no game data is read and normal release builds do not run it.
option(FM4_BUILD_UPSCALER_SMOKE "Build the macOS Vulkan temporal upscaler GPU smoke test" OFF)
if(APPLE AND FM4_BUILD_UPSCALER_SMOKE)
    add_executable(fm4_upscaler_smoke EXCLUDE_FROM_ALL tests/macos_upscaler_smoke.cpp)
    target_link_libraries(fm4_upscaler_smoke PRIVATE rex::runtime)
endif()

# Uses real host page faults; no game files or GPU are required.
option(FM4_BUILD_MACOS_MEMORY_TESTS "Build macOS guest/GPU page-coherency regression" OFF)
if(APPLE AND FM4_BUILD_MACOS_MEMORY_TESTS)
    add_executable(fm4_macos_page_watch_test EXCLUDE_FROM_ALL
        tests/macos_page_watch_test.cpp
        "${REXSDK_DIR}/src/graphics/shared_memory.cpp")
    target_link_libraries(fm4_macos_page_watch_test PRIVATE rex::runtime)
endif()

# The public board's half-size auction thumbnails: miniz's PNG writer, from the SDK's SDL3 (compiled into this file only).
set_source_files_properties(src/online/thumbnail.cpp PROPERTIES INCLUDE_DIRECTORIES "${REXSDK_DIR}/thirdparty/sdl3/src/video")
