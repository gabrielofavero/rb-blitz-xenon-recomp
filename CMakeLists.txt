# rb_blitz - ReXGlue Recompiled Project
#
# SDK source integration and code generation use the release CMake API.

cmake_minimum_required(VERSION 3.25)
project(rb_blitz LANGUAGES CXX)

option(RBBLITZ_IOS_IMPORTER "Build the separate first-launch iOS importer" OFF)
set(RBBLITZ_IOS OFF)
set(RBBLITZ_XBOX_UWP OFF)
if(ANDROID)
    add_compile_definitions(RB_BLITZ_ANDROID=1)
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
    # The application linker namespace resolves libraries inside the APK.
    set(CMAKE_SKIP_RPATH ON)
    set(RBBLITZ_HOST_BUILD_DIR "" CACHE PATH "Native build containing Android build-time tools")
    if(CMAKE_HOST_WIN32)
        set(RBBLITZ_HOST_TOOL_SUFFIX ".exe")
    endif()
    foreach(tool rb_blitz_fingerprint rb_blitz_toolchain rb_blitz_controller_schemes)
        if(NOT EXISTS "${RBBLITZ_HOST_BUILD_DIR}/${tool}${RBBLITZ_HOST_TOOL_SUFFIX}")
            message(FATAL_ERROR "Build the Android host tools first: missing ${tool}${RBBLITZ_HOST_TOOL_SUFFIX}")
        endif()
    endforeach()
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "WindowsStore")
    set(RBBLITZ_XBOX_UWP ON)
    add_compile_definitions(RB_BLITZ_XBOX_UWP=1 WINAPI_FAMILY=WINAPI_FAMILY_APP NOMINMAX WIN32_LEAN_AND_MEAN)
    string(REGEX REPLACE "[/\\\\]+$" "" RBBLITZ_XBOX_SDK_VERSION "$ENV{WindowsSDKVersion}")
    set(RBBLITZ_XBOX_CPPWINRT "$ENV{WindowsSdkDir}/Include/${RBBLITZ_XBOX_SDK_VERSION}/cppwinrt")
    set(RBBLITZ_HOST_BUILD_DIR "" CACHE PATH "Desktop Windows build containing build-time tools")
    set(RBBLITZ_HOST_TOOL_SUFFIX ".exe")
    foreach(tool rb_blitz_fingerprint rb_blitz_toolchain rb_blitz_controller_schemes rb_blitz_native_embed_config)
        if(NOT EXISTS "${RBBLITZ_HOST_BUILD_DIR}/${tool}.exe")
            message(FATAL_ERROR "Build the Windows desktop host tools first: missing ${tool}.exe")
        endif()
    endforeach()
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    set(RBBLITZ_IOS ON)
    add_compile_definitions(RB_BLITZ_IOS=1)
    set(RBBLITZ_HOST_BUILD_DIR "" CACHE PATH "Native Mac build containing build-time tools")
    foreach(tool rb_blitz_fingerprint rb_blitz_toolchain)
        if(NOT EXISTS "${RBBLITZ_HOST_BUILD_DIR}/${tool}")
            message(FATAL_ERROR "Build native tools first with installer/ios/build.sh: missing ${tool}")
        endif()
    endforeach()
endif()

if(RBBLITZ_IOS_IMPORTER AND NOT RBBLITZ_IOS)
    message(FATAL_ERROR "RBBLITZ_IOS_IMPORTER requires an iOS target")
endif()

if(APPLE)
    enable_language(OBJCXX)
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(WIN32)
    # rb_blitz.rc compiles assets/icon/blitz.ico into the executable. project() enables
    # only CXX, so the resource compiler has to be turned on explicitly before the
    # .rc is handed to a target.
    enable_language(RC)
endif()

# The path of the machine that built a payload must not travel inside it. Every
# REXLOG_*/REX_ASSERT macro expands to a __FILE__ literal, so without the mapping
# below the checkout path is embedded in all three payload binaries - measured
# before adding it: 8 hits in rb_blitz.exe, 122 in rexruntime.dll and 18 in
# rexgpu-xenos.dll, every one of them this repository's own absolute path
# (docs/tech-guides/distributable.md). Mapping the source and build trees to relative names
# keeps the file name useful in a log and drops the developer's disk out of it.
#
# It has to be set before the direct SDK add_subdirectory() call:
# a directory property is inherited by subdirectories added after it, so the
# SDK's own libraries get the mapping too. MSVC is not covered (it needs /pathmap
# and /d1trimfile, and nothing builds the game with it here);
# scripts/setup/audit_distributable.ps1 is what refuses a payload that leaks anyway.
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    add_compile_options("-ffile-prefix-map=${CMAKE_SOURCE_DIR}=.")
    add_compile_options("-ffile-prefix-map=${CMAKE_BINARY_DIR}=.")
endif()

# Include Vulkan in dev and shipping builds, including configurations made without a preset.
# The SDK and project default to both available desktop graphics backends.
option(REXGLUE_USE_VULKAN "Enable Vulkan graphics backend" ON)
if(RBBLITZ_XBOX_UWP)
    set(REXGLUE_USE_VULKAN OFF)
endif()
set(REXGLUE_GPU_VULKAN "${REXGLUE_USE_VULKAN}")
set(REXGLUE_VULKAN_SOURCE_ROOT "${CMAKE_BINARY_DIR}/_deps/rex-vulkan"
    CACHE PATH "Prepared pinned Vulkan dependency sources")
# The SDK's thirdparty configuration forces BUILD_TESTING=OFF for its dependencies.
# Preserve an explicit parent request so our host diagnostics/tests can still build.
if(DEFINED BUILD_TESTING)
    set(RBBLITZ_REQUESTED_BUILD_TESTING "${BUILD_TESTING}")
endif()
set(REXSDK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/rexglue-sdk" CACHE PATH "ReXGlue SDK source directory")
if(NOT EXISTS "${REXSDK_DIR}/CMakeLists.txt")
    message(FATAL_ERROR "ReXGlue SDK sources are missing at ${REXSDK_DIR}")
endif()
# SDK install-relative paths require an absolute prefix. glslang's Windows
# default must not replace the project's prefix during a later regeneration.
if(NOT IS_ABSOLUTE "${CMAKE_INSTALL_PREFIX}")
    get_filename_component(_rbblitz_install_prefix "${CMAKE_INSTALL_PREFIX}" ABSOLUTE
        BASE_DIR "${CMAKE_BINARY_DIR}")
    set(CMAKE_INSTALL_PREFIX "${_rbblitz_install_prefix}" CACHE PATH "Install path prefix" FORCE)
    unset(_rbblitz_install_prefix)
endif()
set(CMAKE_INSTALL_PREFIX_INITIALIZED_TO_DEFAULT FALSE)

option(RBBLITZ_USE_INSTALLED_SDK "Use the installed ReXGlue SDK for Blitz instead of building its sources" OFF)
if(RBBLITZ_USE_INSTALLED_SDK)
    find_package(rexglue 0.11.0 EXACT REQUIRED CONFIG)
    # Offline catalogue tools use the SDK's exact source-pinned hash algorithm.
    if(NOT TARGET xxHash::xxhash)
        block()
            set(XXHASH_BUILD_XXHSUM OFF)
            set(BUILD_SHARED_LIBS OFF)
            add_subdirectory("${REXSDK_DIR}/thirdparty/xxHash/cmake_unofficial"
                host-test-deps/xxhash EXCLUDE_FROM_ALL)
        endblock()
    endif()
    if(BUILD_TESTING AND REXGLUE_USE_VULKAN)
        if(NOT TARGET Vulkan::Headers)
            find_package(VulkanHeaders 1.4.357 EXACT REQUIRED CONFIG GLOBAL)
        endif()
        if(NOT TARGET glslang::SPIRV)
            block()
                set(ENABLE_GLSLANG_BINARIES OFF)
                set(ENABLE_SPVREMAPPER OFF)
                set(ENABLE_HLSL OFF)
                set(ENABLE_OPT OFF)
                set(BUILD_TESTING OFF)
                set(SKIP_GLSLANG_INSTALL ON)
                set(ENABLE_RTTI ON)
                set(CMAKE_POLICY_VERSION_MINIMUM 3.10)
                add_subdirectory("${REXSDK_DIR}/thirdparty/glslang"
                    host-test-deps/glslang EXCLUDE_FROM_ALL)
            endblock()
            if(NOT TARGET glslang::SPIRV)
                add_library(glslang::SPIRV ALIAS SPIRV)
            endif()
        endif()
    endif()
else()
    add_subdirectory("${REXSDK_DIR}" rexglue-sdk)
endif()
if(TARGET excrypt)
    set(RBBLITZ_SONG_CRYPTO excrypt)
else()
    enable_language(C)
    set(_song_crypto_dir "${REXSDK_DIR}/thirdparty/excrypt/src")
    add_library(rb_blitz_song_crypto STATIC
        "${_song_crypto_dir}/excrypt_aes.c"
        "${_song_crypto_dir}/excrypt_md5.c"
        "${_song_crypto_dir}/excrypt_sha.c"
        "${_song_crypto_dir}/rijndael.c")
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
        set_source_files_properties("${_song_crypto_dir}/excrypt_aes.c" PROPERTIES COMPILE_OPTIONS "-maes")
    endif()
    target_include_directories(rb_blitz_song_crypto SYSTEM PUBLIC "${_song_crypto_dir}")
    set_target_properties(rb_blitz_song_crypto PROPERTIES POSITION_INDEPENDENT_CODE ON)
    set(RBBLITZ_SONG_CRYPTO rb_blitz_song_crypto)
endif()
include(src/fs/native_song_codecs.cmake)
rexglue_project(rb_blitz OUTPUT_DIR generated/default)
if(DEFINED RBBLITZ_REQUESTED_BUILD_TESTING)
    set(BUILD_TESTING "${RBBLITZ_REQUESTED_BUILD_TESTING}" CACHE BOOL "Build host tests" FORCE)
endif()

# The SDK tracks sources.cmake as a configure dependency, including on the first
# generation, and reloads the source list before compiling the generated code.

# Sources
set(RBBLITZ_SOURCES
    src/main.cpp
    src/hooks/audio_stream.cpp
    src/hooks/gpu_ring_wait.cpp
    src/diag/probe.cpp
    src/diag/probe_overlay.cpp
    src/diag/probe_points.cpp
    src/diag/probe_trace.cpp
    src/diag/framerate_probe.cpp
    src/diag/gameplay_probe.cpp
    src/diag/shader_trace.cpp
    src/diag/boot_heartbeat.cpp
    src/diag/session_logs.cpp
    src/graphics/preparation_assets.cpp
    src/graphics/preparation_state.cpp
    src/graphics/preparation_loading.cpp
    src/graphics/shader_coverage.cpp
    src/graphics/development_coverage.cpp
    src/enhancements.cpp
    src/hooks/content_progress.cpp
    src/hooks/crypto.cpp
    src/hooks/dlc.cpp
    src/fs/native_song_audio.cpp
    src/fs/native_song_audio_decode.cpp
    src/fs/native_song_archive.cpp
    src/fs/native_song_chart.cpp
    src/fs/native_song_edat.cpp
    src/fs/native_song_folders.cpp
    src/fs/native_song_pkg.cpp
    src/fs/native_song_ps3.cpp
    src/fs/native_song_ps3_mogg.cpp
    src/fs/native_song_rb4.cpp
    src/hooks/dlc_refresh.cpp
    src/loading/load_guard.cpp
    src/loading/load_trace.cpp
    src/loading/crash_recovery.cpp
    src/platform/crash_diagnostics.cpp
    src/platform/song_load_monitor.cpp
    src/hooks/hud_layout.cpp
    src/hooks/hud_layout_runtime.cpp
    src/hooks/local_save.cpp
    src/hooks/screenshots.cpp
    src/fs/screenshots.cpp
    src/hooks/menu_filter.cpp
    src/hooks/settings_bridge.cpp
    src/hooks/settings_bridge_hooks.cpp
    src/hooks/note_precision.cpp
    src/library/song_management_guest.cpp
    src/hooks/action_hint_probe.cpp
    src/hooks/input_font_alloc_trace.cpp
    src/hooks/render_settings.cpp
    src/hooks/portrait_layout.cpp
    src/hooks/portrait_camera.cpp
    src/hooks/settings_payload.cpp
    src/fs/menu_archive_cache.cpp
    src/hooks/offline_powerups.cpp
    src/settings/menu_payload.cpp
    src/ui/song_management_payload.cpp
    src/ui/gameplay_presentation.cpp
    src/ui/settings_screen.cpp
    src/ui/input_font_scene.cpp
    src/ui/input_icon_rows.cpp
    # P9's runtime half of the live apply: the one place that knows how a `hot` row reaches the
    # running game (today `graphics.vsync` -> the SDK's own `vsync`, the call R7 already measured).
    src/hooks/hot_apply_runtime.cpp
    src/hooks/shell_music.cpp
    src/hooks/startup_splasher.cpp
    src/hooks/song_sort.cpp
    src/hooks/midi_tracks.cpp
    src/hooks/menu_music_metadata.cpp
    src/hooks/menu_music_now_playing.cpp
    src/input/menu_music_nav.cpp
    src/hooks/ultimate.cpp
    src/fs/payload_overlay.cpp
    src/input/remap.cpp
    src/input/mouse_ui.cpp
    src/input/touch_controls.cpp
    src/input/touch_gestures.cpp
    src/input/native_menu.cpp
    src/input/native_list_draw.cpp
    src/input/native_mesh.cpp
    # P3 of the gameplay-mapping plan: the guest adapter that dispatches a gameplay table's
    # actions through the title's own validated boundary (the controller factory/destructor, the
    # per-frame seam and the press/release boundary), and the pad overlay that bypasses the native
    # preset without blanking input the menus, pause and calibration still need.
    src/hooks/gameplay_input.cpp
    src/hooks/touch_calibration.cpp
    # P2 of the gameplay-mapping plan: the source gates (SDK-free rules) and the title's own input
    # system (the SDK's drivers with the MnK emulation behind the keyboard gate, plus the physical
    # pad sampling a `pad:` gameplay source reads instead of the merged state).
    src/input/source_gates.cpp
    src/input/title_input.cpp
    # P7 of the gameplay-mapping plan: the in-game Controls store. The effective snapshot the poll
    # reads (published again after every commit), the capture state machine and its host devices,
    # the store that owns the controller profile's binding rows, and the token grammar the
    # generated menu, the sandbox and the tests share.
    src/input/effective_input.cpp
    src/input/input_icons.cpp
    src/input/last_device.cpp
    src/input/host_pad.cpp
    src/input/input_capture.cpp
    src/input/input_store.cpp
    src/profile/input_rows.cpp
    src/profile/profile.cpp
    src/profile/profile_apply.cpp
    src/profile/profile_path.cpp
    src/profile/remap.cpp
    # P1 of the gameplay-mapping plan: the two gameplay action tables (SDK-free, shared with
    # Controller Settings so the two processes cannot disagree about what a row means).
    src/profile/gameplay_remap.cpp
    # P6's addition to the coordinator-owned list: the Ultimate provider adapter (the ark index
    # reader, the shape check over the payload's own definitions, the row bindings and the
    # provider's settings file). SDK-free.
    src/settings/ultimate_adapter.cpp
    # P11a's addition: the rest of the store, now that a boot consumes it. The service, the store,
    # the path file and the migration (P3), the capability/policy pair (P4), the service-backed
    # guest sink and the boot wiring itself. All SDK-free except src/settings/boot.cpp, which is the
    # game's half (it reads and writes cvars).
    src/settings/graphics_settings.cpp
    src/settings/runtime_settings.cpp
    src/settings/runtime_values.cpp
    src/settings/legacy_logging.cpp
    src/settings/store.cpp
    src/settings/paths.cpp
    src/settings/migration.cpp
    src/settings/service.cpp
    src/settings/cvars.cpp
    src/settings/capabilities.cpp
    src/settings/graphics_policy.cpp
    src/settings/bridge_sink.cpp
    src/settings/boot.cpp
    src/settings/graphics_boot.cpp
    # P2's addition: the game window's own size (fit the decorated window into the display's usable
    # area without changing its aspect, and the logical/physical conversion the SDK's window cvars
    # are expressed in). SDK-free; the boot is the caller and the probe is Win32, like ProbeDisplay.
    src/settings/window_policy.cpp
    src/settings/display_runtime.cpp
    # Application strategy selects which committed settings apply to the
    # running game or await restart; the restart coordinator owns the
    # exactly-once request, the rebuilt command line and the bootstrap's verified-identity wait).
    # SDK-free. The strategy reads the schema's apply-policy table, so model and schema come
    # with it; the restart coordinator's caller is the boot wiring, which is the coordinator's.
    src/settings/model.cpp
    src/settings/schema.cpp
    src/settings/hot_apply.cpp
    # Menu compatibility owns the visibility matrix, fixed 50-song
    # pool, the rename's scope). SDK-free, and read by the menu hooks the mod already owns.
    src/settings/menu_compat.cpp
    src/platform/game_restart.cpp
    src/platform/window_host.cpp
    src/platform/exit_deadline.cpp
    src/platform/runtime_symbol.cpp
    src/platform/virtual_keyboard.cpp
    # The compiled-DTA parser, promoted out of the test-only targets: the provider adapter reads
    # the payload's own definitions with it at boot (it was P1's authoring module, with no
    # production consumer until P6). The cipher it shares with menu_options.cpp is already here.
    src/ui/dtb_author.cpp
    src/ui/menu_options.cpp
    # The help captions (owner request, 2026-10-13): the retail-page text resolver the observer
    # reads (SDK-free) and the two halves that feed it - the per-frame guest-UI observer, and the
    # ImGui overlay the captions are drawn on.
    src/ui/help_topics.cpp
    src/ui/help_overlay.cpp
    src/ui/fps_overlay.cpp
    src/ui/notification_overlay.cpp
    src/ui/achievements_overlay.cpp
    src/ui/portrait_dialog.cpp
    src/ui/boot_loading_art.cpp
    src/ui/boot_loading_icon.cpp
    src/ui/menu_music_player.cpp
    src/ui/menu_music_artwork.cpp
    src/ui/keyboard_theme.cpp
    src/hooks/help_observer.cpp
    # P0 of the RhythmVerse store plan: the catalogue client and its URL/byte policy (SDK-free) plus
    # the WinHTTP transport seam the store's worker threads will use. Nothing in the game calls the
    # transport yet; P0's proof is the hermetic `store_client` suite plus its manual `--live-list` arm.
    src/store/rhythmverse_client.cpp
    # P6: the store's settings as its workers read them (an immutable snapshot) and the hot applier's
    # row -> snapshot mapping. SDK-free; the runtime applier is src/hooks/hot_apply_runtime.cpp.
    src/store/store_settings.cpp
    # P2's data-layer instrument: the `netcache_init` rewrite that points the retail store at a
    # local (host-file) server (SDK-free, so its own suite covers it), the path probe that names
    # the store records the guest resolves and opens, and the request model + front-menu writer
    # skeleton the chosen seam (A) is built on.
    src/store/store_payload.cpp
    src/store/store_probe.cpp
    src/store/store_metadata.cpp
    # P3's data lane: the store's own records are answered from the file cache's loaded-file
    # container (the measured seam), so the policy that decides *what* to serve is SDK-free
    # (store_serve.cpp) while the guest-side half that inserts it is not (store_fetch.cpp).
    src/store/store_serve.cpp
    src/store/store_fetch.cpp
    # P5: the download pipeline's policy core (SDK-free), the staging/commit rules and the job
    # service behind the `rbbz-store/download/` bridge commands. The streaming transport is
    # Windows-only and appended below, like store_http.cpp.
    src/store/store_download.cpp
    src/store/store_install.cpp
    src/store/store_download_service.cpp
    # P4: the search's field, request and answer (SDK-free) plus the worker that performs it.
    # The worker is Windows-only (it includes store_http.h) and is appended below.
    src/store/store_search.cpp
    # P7's polish: the in-memory page cache both workers share (TTL, bound, single flight) and the
    # sentences the caption strip draws about the store (credit, loading, empty, offline). Both are
    # SDK-free, so their suites walk them without a boot or a socket.
    src/store/store_page_cache.cpp
    src/store/store_catalogue_status.cpp
    # The Downloaded mark uses an SDK-free (artist, title) index and a builder that reads
    # every loaded package's songs.dta, and the shared package reader the menu-music pool also uses.
    src/store/store_library_index.cpp
    src/store/store_library.cpp
    src/fs/dlc_song_metadata.cpp
    src/library/song_management.cpp
    src/library/song_management_runtime.cpp
    # The engine's platform texture container and its DXT blocks (src/assets/texture_codec.h):
    # the store's album art encodes with it, and controller slot tooling decodes with it.
    # SDK-free, so the suites cover it without a boot.
    src/assets/texture_codec.cpp
    src/assets/input_font_atlas.cpp
    src/assets/texture_override.cpp
    src/controller_schemes/schemes.cpp
    src/controller_schemes/png_wic.cpp
    # P3's album art, host half: the key/path/URL rules and the texture cache the guest's art
    # request reads. The fetch and the image decode are Windows-only and appended below.
    src/store/album_art.cpp
    # M1: the static messages feed model, local fallback and one-shot host coordinator.
    src/messages/messages_api.cpp
    src/messages/messages_cache.cpp
    src/messages/messages_service.cpp
    src/messages/messages_guest.cpp
    src/messages/messages_update.cpp
)

if(WIN32)
    # WinHTTP lives behind one file so the policy stays testable without a network. Windows Imaging
    # Component decodes the cover the API serves (src/store/album_art_service.cpp is the only file
    # that uses it), which is why `windowscodecs`/`ole32` are linked below.
    list(APPEND RBBLITZ_SOURCES src/platform/image_decode_wic.cpp src/store/store_http.cpp src/store/store_transfer_winhttp.cpp
         src/store/store_search_service.cpp src/store/store_catalogue.cpp
         src/store/album_art_service.cpp)
    list(APPEND RBBLITZ_SOURCES src/messages/messages_runtime.cpp
         src/messages/messages_update_runtime.cpp)
else()
    # The non-Windows decoder uses the SDK's vendored stb_image header and is
    # shared by controller art and store album art.
    list(APPEND RBBLITZ_SOURCES
        src/platform/image_decode_stb.cpp
        src/store/store_search_service.cpp
        src/store/store_catalogue.cpp
        src/store/album_art_service.cpp
        src/messages/messages_runtime.cpp
        src/messages/messages_update_runtime.cpp)
    if(RBBLITZ_IOS)
        list(APPEND RBBLITZ_SOURCES src/store/store_apple.mm src/platform/ios_runtime.mm
            src/platform/ios_display.mm src/platform/ios_render_budget.mm src/platform/ios_startup.mm
            src/platform/ios_screenshot_library.mm src/platform/ios_graphics_cache.mm)
        set_source_files_properties(src/store/store_apple.mm src/platform/ios_runtime.mm
            src/platform/ios_display.mm src/platform/ios_render_budget.mm src/platform/ios_startup.mm
            src/platform/ios_screenshot_library.mm src/platform/ios_graphics_cache.mm
            PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    elseif(ANDROID)
        list(APPEND RBBLITZ_SOURCES src/platform/android_lifecycle.cpp
            src/platform/android_screenshot_library.cpp src/store/store_android.cpp)
    else()
        list(APPEND RBBLITZ_SOURCES src/store/store_curl.cpp)
    endif()
endif()

if(RBBLITZ_XBOX_UWP)
    list(REMOVE_ITEM RBBLITZ_SOURCES src/platform/crash_diagnostics.cpp)
    list(APPEND RBBLITZ_SOURCES src/platform/xbox_dlc_path.cpp src/ui/xbox_app_mode.cpp)
    add_executable(rb_blitz WIN32 ${RBBLITZ_SOURCES})
    target_include_directories(rb_blitz SYSTEM PRIVATE
        "${RBBLITZ_XBOX_CPPWINRT}" "${REXSDK_DIR}/thirdparty/sdl3/include")
    # Clang's implicit desktop VC search path can resolve default CRT libraries
    # before the Store directory. Link the Store import libraries explicitly.
    set(RBBLITZ_XBOX_STORE_LIB_DIR "$ENV{VCToolsInstallDir}/lib/x64/store")
    if(NOT EXISTS "${RBBLITZ_XBOX_STORE_LIB_DIR}/msvcrt.lib")
        message(FATAL_ERROR "Xbox builds require the x64 Visual C++ Store libraries (vcvarsall x64 store).")
    endif()
    target_link_directories(rb_blitz BEFORE PRIVATE "${RBBLITZ_XBOX_STORE_LIB_DIR}")
    set(RBBLITZ_XBOX_CRT_SUFFIX "$<$<CONFIG:Debug>:d>")
    target_link_libraries(rb_blitz PRIVATE
        "${RBBLITZ_XBOX_STORE_LIB_DIR}/msvcrt${RBBLITZ_XBOX_CRT_SUFFIX}.lib"
        "${RBBLITZ_XBOX_STORE_LIB_DIR}/msvcprt${RBBLITZ_XBOX_CRT_SUFFIX}.lib"
        "${RBBLITZ_XBOX_STORE_LIB_DIR}/vcruntime${RBBLITZ_XBOX_CRT_SUFFIX}.lib")
    target_link_options(rb_blitz PRIVATE "LINKER:/APPCONTAINER"
        "LINKER:/NODEFAULTLIB:msvcrt${RBBLITZ_XBOX_CRT_SUFFIX}.lib"
        "LINKER:/NODEFAULTLIB:msvcprt${RBBLITZ_XBOX_CRT_SUFFIX}.lib"
        "LINKER:/NODEFAULTLIB:vcruntime${RBBLITZ_XBOX_CRT_SUFFIX}.lib")
elseif(ANDROID)
    add_library(rb_blitz SHARED ${RBBLITZ_SOURCES})
elseif(WIN32)
    # rb_blitz.rc carries the Windows resources (assets/icon/blitz.ico) and the WIN32
    # subsystem is already selected, so the icon applies to the GUI executable.
    #
    # The resource compiler does not report the files it inlines, so bind the
    # icon to the resource object by hand: without this, swapping the .ico
    # leaves the stale icon linked in until the .rc itself changes.
    set_source_files_properties(rb_blitz.rc PROPERTIES
        OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/assets/icon/blitz.ico")
    add_executable(rb_blitz WIN32 ${RBBLITZ_SOURCES} rb_blitz.rc)
else()
    add_executable(rb_blitz ${RBBLITZ_SOURCES})
endif()

include(cmake/TranslationCatalog.cmake)
target_link_libraries(rb_blitz PRIVATE rb_blitz_localization)
set(RBBLITZ_SONG_VERSION_UNICODE "${CMAKE_CURRENT_BINARY_DIR}/library/song_version_unicode.inc")
add_custom_command(OUTPUT "${RBBLITZ_SONG_VERSION_UNICODE}"
    COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/scripts/assets/song_version_unicode.py"
        "${RBBLITZ_SONG_VERSION_UNICODE}"
    DEPENDS scripts/assets/song_version_unicode.py
    VERBATIM)
add_library(rb_blitz_song_versions STATIC
    src/library/song_versions.cpp "${RBBLITZ_SONG_VERSION_UNICODE}")
target_compile_features(rb_blitz_song_versions PRIVATE cxx_std_20)
set_target_properties(rb_blitz_song_versions PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(rb_blitz_song_versions PRIVATE src "${CMAKE_CURRENT_BINARY_DIR}/library")
target_link_libraries(rb_blitz PRIVATE rb_blitz_song_versions)
add_custom_target(rb_blitz_translation_policy
    COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/scripts/assets/translation_catalog.py"
        --catalog-dir "${CMAKE_CURRENT_SOURCE_DIR}/assets/translations"
        --source-root "${CMAKE_CURRENT_SOURCE_DIR}"
    COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/scripts/messages/generate_feed.py" --check
    COMMENT "Checking catalog references and bundled messages"
    VERBATIM)
add_dependencies(rb_blitz rb_blitz_translation_policy)
target_include_directories(rb_blitz SYSTEM PRIVATE "${REXSDK_DIR}/thirdparty/tomlplusplus/include")

# Application dialogs consume ImGui headers through the SDK's public UI contract.
# Source builds expose the matching vendored headers; installed builds retain
# the same header version from the checked SDK source tree.
if(TARGET imgui)
    target_include_directories(rb_blitz PRIVATE
        $<TARGET_PROPERTY:imgui,INTERFACE_INCLUDE_DIRECTORIES>)
else()
    target_include_directories(rb_blitz PRIVATE
        "${REXSDK_DIR}/thirdparty/imgui")
endif()

rexglue_setup_target(rb_blitz)

option(RBBLITZ_GUEST_PROFILE_GENERATE "Instrument recompiled guest code for Clang PGO" OFF)
set(RBBLITZ_GUEST_PROFILE_USE "" CACHE FILEPATH "Merged Clang PGO profile for recompiled guest code")
if(RBBLITZ_GUEST_PROFILE_GENERATE OR RBBLITZ_GUEST_PROFILE_USE)
    if(RBBLITZ_GUEST_PROFILE_GENERATE AND RBBLITZ_GUEST_PROFILE_USE)
        message(FATAL_ERROR "Select one guest profile mode for this build")
    endif()
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "^(Apple)?Clang$" OR
       NOT CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "GNU")
        message(FATAL_ERROR "Guest PGO requires the Clang C++ driver")
    endif()
    if(NOT TARGET rb_blitz_recompiled)
        message(FATAL_ERROR "Generate the guest sources before configuring guest PGO")
    endif()
    if(RBBLITZ_GUEST_PROFILE_GENERATE)
        target_compile_options(rb_blitz_recompiled PRIVATE -fprofile-generate)
        target_link_options(rb_blitz PRIVATE -fprofile-generate)
        if(ANDROID OR CMAKE_SYSTEM_NAME STREQUAL "iOS")
            target_compile_options(rb_blitz_recompiled PRIVATE -fprofile-update=atomic)
            target_sources(rb_blitz PRIVATE src/diag/mobile_guest_profile.cpp)
            target_compile_definitions(rb_blitz PRIVATE RB_BLITZ_MOBILE_GUEST_PROFILE=1)
        endif()
    else()
        get_filename_component(RBBLITZ_GUEST_PROFILE_PATH "${RBBLITZ_GUEST_PROFILE_USE}" ABSOLUTE)
        if(NOT EXISTS "${RBBLITZ_GUEST_PROFILE_PATH}" OR IS_DIRECTORY "${RBBLITZ_GUEST_PROFILE_PATH}")
            message(FATAL_ERROR "Guest PGO profile is not a file: ${RBBLITZ_GUEST_PROFILE_PATH}")
        endif()
        target_compile_options(rb_blitz_recompiled PRIVATE "-fprofile-use=${RBBLITZ_GUEST_PROFILE_PATH}")
        set_property(SOURCE ${REXGLUE_ENTRYPOINT_GENERATED_SOURCES} APPEND PROPERTY
            OBJECT_DEPENDS "${RBBLITZ_GUEST_PROFILE_PATH}")
    endif()
endif()

# The SDK tracks provider and SDL outputs as link dependencies, so a changed
# runtime module relinks the host and restages the current files.
rexglue_get_runtime_files(rb_blitz RBBLITZ_RUNTIME_FILES)

if(APPLE)
    target_sources(rb_blitz PRIVATE src/ui/apple_font.cpp)
    target_link_libraries(rb_blitz PRIVATE "-framework CoreText" "-framework CoreFoundation")
endif()
if(RBBLITZ_IOS_IMPORTER)
    include(installer/ios/importer.cmake)
endif()
if(RBBLITZ_XBOX_UWP)
    include(installer/xbox/importer.cmake)
endif()
if(ANDROID)
    include(installer/android/importer.cmake)
    target_link_libraries(rb_blitz PRIVATE android log ${CMAKE_DL_LIBS})
    file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/android-native-files.txt"
        CONTENT "$<TARGET_FILE:rb_blitz>\n$<TARGET_FILE:blitz_setup>\n$<JOIN:${RBBLITZ_RUNTIME_FILES},\n>\n")
endif()
if(RBBLITZ_IOS)
    target_link_libraries(rb_blitz PRIVATE "-framework UIKit" "-framework Foundation"
        "-framework Metal" "-framework QuartzCore" "-framework CoreGraphics" "-framework Photos"
        "-framework AVFAudio")
    set_target_properties(rb_blitz PROPERTIES
        MACOSX_BUNDLE FALSE
        OBJCXX_STANDARD 23 OBJCXX_STANDARD_REQUIRED ON
        INSTALL_RPATH "@executable_path/Frameworks" BUILD_WITH_INSTALL_RPATH ON)
elseif(APPLE)
    target_sources(rb_blitz PRIVATE src/settings/display_probe_mac.mm)
    target_link_libraries(rb_blitz PRIVATE "-framework AppKit" "-framework Metal")
    set_target_properties(rb_blitz PROPERTIES OBJCXX_STANDARD 23 OBJCXX_STANDARD_REQUIRED ON)
endif()
if(WIN32 AND NOT RBBLITZ_XBOX_UWP)
    # Acceptance-only diagnostic opener. The game gives this process the fixed
    # Releases URL; it writes the URL to an inherited environment path.
    add_executable(rb_blitz_messages_browser_stub
        scripts/acceptance/messages_browser_stub.cpp)
    add_executable(rb_blitz_load_monitor WIN32 tools/song_load_monitor_main.cpp
        src/platform/song_load_monitor.cpp src/platform/game_restart.cpp)
    target_include_directories(rb_blitz_load_monitor PRIVATE src)
    target_link_libraries(rb_blitz_load_monitor PRIVATE shell32)
    target_link_libraries(rb_blitz_load_monitor PRIVATE rb_blitz_localization)
    add_dependencies(rb_blitz rb_blitz_load_monitor)
    add_executable(rb_blitz_function_registration_probe tools/function_registration_probe.cpp)
    target_link_libraries(rb_blitz_function_registration_probe PRIVATE rex::sdk)
endif()

# P0 of the RhythmVerse store plan: its JSON dependency is the copy the SDK tree already vendors
# (inja's single-header nlohmann 3.11.3, MIT) - no new third-party code is added to the project - and
# the transport links WinHTTP (src/store/store_http.cpp is the only file that includes it).
target_include_directories(rb_blitz PRIVATE
    "${REXSDK_DIR}/thirdparty/inja/third_party/include")
if(NOT WIN32)
    target_include_directories(rb_blitz PRIVATE "${REXSDK_DIR}/thirdparty/stb")
endif()
set(RBBLITZ_PINS "${CMAKE_CURRENT_SOURCE_DIR}/installer/config/pins.toml")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${RBBLITZ_PINS}")
file(STRINGS "${RBBLITZ_PINS}" RBBLITZ_PIN_LINES)
set(RBBLITZ_IN_INSTALLER OFF)
set(RBBLITZ_GAME_VERSION "")
foreach(RBBLITZ_PIN_LINE IN LISTS RBBLITZ_PIN_LINES)
    string(STRIP "${RBBLITZ_PIN_LINE}" RBBLITZ_PIN_LINE)
    if(RBBLITZ_PIN_LINE STREQUAL "[installer]")
        set(RBBLITZ_IN_INSTALLER ON)
    elseif(RBBLITZ_PIN_LINE MATCHES "^\\[")
        set(RBBLITZ_IN_INSTALLER OFF)
    elseif(RBBLITZ_IN_INSTALLER AND RBBLITZ_PIN_LINE MATCHES
           "^version[ \t]*=[ \t]*\"([0-9]+\\.[0-9]+\\.[0-9]+)\"$")
        set(RBBLITZ_GAME_VERSION "${CMAKE_MATCH_1}")
    endif()
endforeach()
if(NOT RBBLITZ_GAME_VERSION)
    message(FATAL_ERROR "installer/config/pins.toml [installer] version is missing or invalid")
endif()
target_compile_definitions(rb_blitz PRIVATE "RBBLITZ_GAME_VERSION=\"${RBBLITZ_GAME_VERSION}\"")
if(NOT RBBLITZ_XBOX_UWP)
    target_compile_definitions(rb_blitz PRIVATE RB_BLITZ_TOUCH_HUD=1)
endif()
message(STATUS "rb_blitz: game version ${RBBLITZ_GAME_VERSION}")
# A checkout boot runs rb_blitz.exe from the build tree; make its offline fallback available there
# too. The installer stages the canonical source file separately in make_payload.ps1.
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/assets/messages")
configure_file(assets/messages/feed.json
    "${CMAKE_CURRENT_BINARY_DIR}/assets/messages/feed.json" COPYONLY)
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/config/graphics_preparation.json" RBBLITZ_PREPARATION_CATALOGUE)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/config/graphics_preparation.json")
configure_file(src/graphics/preparation_catalogue.h.in
    "${CMAKE_CURRENT_BINARY_DIR}/generated/preparation_catalogue.h" @ONLY)
# P9: the reviewable, byte-free catalogue travels with the executable. Packaging
# verifies that this build-tree copy is also the catalogue embedded in the PE.
configure_file(config/graphics_preparation.json
    "${CMAKE_CURRENT_BINARY_DIR}/graphics-preparation.json" COPYONLY)
if(WIN32)
    configure_file(scripts/diagnostics/collect_diagnostics.ps1
        "${CMAKE_CURRENT_BINARY_DIR}/collect_diagnostics.ps1" COPYONLY)
    configure_file("scripts/diagnostics/Collect Diagnostics.cmd"
        "${CMAKE_CURRENT_BINARY_DIR}/Collect Diagnostics.cmd" COPYONLY)
endif()
target_include_directories(rb_blitz PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
# The installed PE must not carry developer machine paths. Keep the development
# directory gate as a digest, and resolve its journal relative to that directory.
file(REAL_PATH "${CMAKE_CURRENT_BINARY_DIR}" RBBLITZ_DEVELOPMENT_DIRECTORY)
if(WIN32)
    string(TOLOWER "${RBBLITZ_DEVELOPMENT_DIRECTORY}" RBBLITZ_DEVELOPMENT_DIRECTORY)
endif()
string(SHA256 RBBLITZ_DEVELOPMENT_DIRECTORY_HASH "${RBBLITZ_DEVELOPMENT_DIRECTORY}")
file(RELATIVE_PATH RBBLITZ_DEVELOPMENT_JOURNAL "${CMAKE_CURRENT_BINARY_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/out/shader-coverage/discoveries.jsonl")
set_source_files_properties(src/graphics/development_coverage.cpp PROPERTIES COMPILE_DEFINITIONS
    "RBBLITZ_DEVELOPMENT_DIRECTORY_HASH=\"${RBBLITZ_DEVELOPMENT_DIRECTORY_HASH}\";RBBLITZ_DEVELOPMENT_JOURNAL=\"${RBBLITZ_DEVELOPMENT_JOURNAL}\"")
target_link_libraries(rb_blitz PRIVATE xxhash ${RBBLITZ_SONG_CRYPTO} rb_blitz_native_song_codecs)
if(NOT RBBLITZ_XBOX_UWP)
    target_link_libraries(rb_blitz PRIVATE SDL3::SDL3)
endif()
if(RBBLITZ_IOS OR ANDROID OR (WIN32 AND NOT RBBLITZ_XBOX_UWP))
    target_sources(rb_blitz PRIVATE src/fs/screenshot_png.cpp)
endif()
if(RBBLITZ_XBOX_UWP)
    target_link_libraries(rb_blitz PRIVATE winhttp windowscodecs WindowsApp)
elseif(WIN32)
    target_link_libraries(rb_blitz PRIVATE winhttp windowscodecs ole32 runtimeobject dbghelp shell32 user32 gdi32)
elseif(NOT RBBLITZ_IOS AND NOT ANDROID)
    # The native adapter uses curl_url() for strict HTTPS URL parsing.
    find_package(CURL 7.62 REQUIRED)
    target_link_libraries(rb_blitz PRIVATE CURL::libcurl ${CMAKE_DL_LIBS})
endif()

if((WIN32 AND NOT RBBLITZ_XBOX_UWP) OR CMAKE_SYSTEM_NAME STREQUAL "Linux" OR (APPLE AND NOT RBBLITZ_IOS))
    # Native desktop first-launch importers use the same SDK-free transaction
    # core as the Windows setup helper.
    add_library(rb_blitz_game_import_core STATIC
        installer/src/game_import_core.cpp
        installer/src/stfs.cpp
        installer/src/inflate.cpp
        installer/src/util.cpp
        src/util/game_fingerprint.cpp
        src/util/sha256.cpp)
    target_include_directories(rb_blitz_game_import_core PUBLIC installer/src src)
    target_compile_features(rb_blitz_game_import_core PUBLIC cxx_std_20)
    if(WIN32)
        target_compile_definitions(rb_blitz_game_import_core PRIVATE
            _CRT_SECURE_NO_WARNINGS WIN32_LEAN_AND_MEAN NOMINMAX)
    endif()
    include(installer/portable/ultimate.cmake)
    target_sources(rb_blitz PRIVATE installer/desktop/setup.cpp installer/ios/import_session.cpp)
    target_include_directories(rb_blitz PRIVATE installer/ios)
    target_compile_definitions(rb_blitz PRIVATE RBBLITZ_DESKTOP_PORTABLE=1)
    target_link_libraries(rb_blitz PRIVATE rb_blitz_ultimate_import_core)
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_executable(rb_blitz_linux_launcher installer/linux/importer_main.cpp)
    target_link_libraries(rb_blitz_linux_launcher PRIVATE rb_blitz_game_import_core rb_blitz_localization)
    set_target_properties(rb_blitz PROPERTIES BUILD_RPATH "$ORIGIN" INSTALL_RPATH "$ORIGIN")
elseif(APPLE AND NOT RBBLITZ_IOS)
    include(installer/macos/setup.cmake)
    add_executable(rb_blitz_macos_launcher installer/macos/importer_main.mm)
    set_target_properties(rb_blitz_macos_launcher PROPERTIES
        OBJCXX_STANDARD 20 OBJCXX_STANDARD_REQUIRED ON)
    target_link_libraries(rb_blitz_macos_launcher PRIVATE rb_blitz_ultimate_import_core rb_blitz_macos_setup rb_blitz_localization "-framework Cocoa")
    set_target_properties(rb_blitz PROPERTIES
        BUILD_RPATH "@executable_path;@loader_path"
        INSTALL_RPATH "@executable_path;@loader_path")
endif()

# Runtime input artwork is required even when host tests are disabled.
# The packer validates source images and stages the internal keyboard layout
# beside the selectable controller packages.
if(WIN32)
    if(RBBLITZ_XBOX_UWP)
        add_executable(rb_blitz_controller_schemes IMPORTED GLOBAL)
        set_target_properties(rb_blitz_controller_schemes PROPERTIES
            IMPORTED_LOCATION "${RBBLITZ_HOST_BUILD_DIR}/rb_blitz_controller_schemes.exe")
    else()
        add_executable(rb_blitz_controller_schemes
            tools/controller_schemes_main.cpp
            src/controller_schemes/schemes.cpp
            src/controller_schemes/png_wic.cpp
            src/assets/texture_codec.cpp)
        target_include_directories(rb_blitz_controller_schemes PRIVATE src)
        target_link_libraries(rb_blitz_controller_schemes PRIVATE windowscodecs ole32)
    endif()
    add_custom_target(rb_blitz_controller_art
        COMMAND powershell.exe -NoProfile -ExecutionPolicy Bypass -File
            ${CMAKE_CURRENT_SOURCE_DIR}/scripts/controllers/controller_schemes.ps1
            -ToolPath $<TARGET_FILE:rb_blitz_controller_schemes>
            -Validate -Pack -Destination
            $<TARGET_FILE_DIR:rb_blitz>/assets/controller/schemes
        DEPENDS rb_blitz_controller_schemes
        VERBATIM)
    add_dependencies(rb_blitz rb_blitz_controller_art)
endif()

# Native packagers use the same parser and image validation as the game.
if((APPLE AND NOT RBBLITZ_IOS) OR CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_executable(rb_blitz_controller_schemes
        tools/controller_schemes_main.cpp
        src/controller_schemes/schemes.cpp
        src/controller_schemes/png_wic.cpp
        src/platform/image_decode_stb.cpp
        src/assets/texture_codec.cpp)
    target_include_directories(rb_blitz_controller_schemes PRIVATE
        src "${REXSDK_DIR}/thirdparty/stb")
endif()

if(NOT CMAKE_CROSSCOMPILING AND NOT TARGET rb_blitz_native_embed_config)
    add_executable(rb_blitz_native_embed_config EXCLUDE_FROM_ALL installer/tools/embed_config.cpp)
endif()
if(APPLE)
    # MoltenVK fetches these pinned dependencies through CPM. Copy their notices
    # to stable build paths rather than teaching the packager about CPM caches.
    configure_file("${SPIRV-Cross_SOURCE_DIR}/LICENSE"
        "${CMAKE_BINARY_DIR}/licenses/spirv-cross-LICENSE" COPYONLY)
    configure_file("${cereal_SOURCE_DIR}/LICENSE"
        "${CMAKE_BINARY_DIR}/licenses/cereal-LICENSE" COPYONLY)
endif()

# The store's fault logger (src/store/store_probe.cpp) prints host frames, which are resolved
# against `rb_blitz.map` by out/_swap/fault_lookup.py - and the map has to come from the same link
# as the binary or the symbols are noise (measured 2026-10-22: a map one build old named nothing
# real). Off by default; a measurement boot asks for it:
#   cmake --preset win-amd64-release -DRBBLITZ_LINK_MAP=ON
#   cmake --build --preset win-amd64-release --target rb_blitz
if(RBBLITZ_LINK_MAP)
    target_link_options(rb_blitz PRIVATE -Xlinker /MAP)
endif()

# Which graphics backends the GPU plugin was compiled with, in the order the in-game *Renderer*
# row should offer them. The same two variables decide what `rexgpu-xenos.dll` contains (the SDK
# reads them itself), so passing them on as one string keeps the two in step: the row can never
# offer a backend the plugin does not have, and it never hides one it does. The boot reads this in
# src/settings/boot.cpp (every backend gets a capability probe of its own).
set(RBBLITZ_BACKENDS "")
if(TARGET rex::gpu-xenos-d3d12)
    list(APPEND RBBLITZ_BACKENDS d3d12)
endif()
if(TARGET rex::gpu-xenos-vulkan)
    list(APPEND RBBLITZ_BACKENDS vulkan)
endif()
string(REPLACE ";" "," RBBLITZ_BACKENDS_ARG "${RBBLITZ_BACKENDS}")
target_compile_definitions(rb_blitz PRIVATE "RBBLITZ_BACKENDS=\"${RBBLITZ_BACKENDS_ARG}\"")
message(STATUS "rb_blitz: renderer row will offer ${RBBLITZ_BACKENDS_ARG}")

# Game fingerprint gate
#
# config/game_fingerprints.toml records the sizes and SHA-256 digests of the
# supported Rock Band Blitz dump. Recompiled code is only valid for that dump, so
# the gate below runs before codegen and fails the build when game/default.xex is
# something else - a wrong revision produces a binary that executes addresses
# which do not exist locally, and that failure is much harder to read than this
# one. Two consumers, one parser: this gate, and the boot identity line in
# src/rb_blitz_app.h that logs which revision the running build was made for.
# The gate checks the codegen input only; the 360 MB archive rows are audited on
# demand with `rb_blitz_fingerprint --all` (docs/tech-guides/build-and-run.md).
#
# A deliberately modified content root (Rock Band Blitz Ultimate, see
# docs/tech-guides/ultimate-compat.md) is a supported configuration, so it can be allowed:
# codegen still runs on whatever local default.xex is present, but the mismatch is
# then reported instead of fatal.
option(RBBLITZ_ALLOW_MODIFIED_GAME_DATA
    "Allow building when game/ is not the dump config/game_fingerprints.toml describes" OFF)

set(RBBLITZ_FINGERPRINT_FILE "${CMAKE_CURRENT_SOURCE_DIR}/config/game_fingerprints.toml")
set(RBBLITZ_GAME_DIR "${CMAKE_CURRENT_SOURCE_DIR}/game")
set(RBBLITZ_EXPECTED_HEADER "${CMAKE_CURRENT_SOURCE_DIR}/generated/fingerprint_expected.h")

if(RBBLITZ_IOS OR RBBLITZ_XBOX_UWP OR ANDROID)
    add_executable(rb_blitz_fingerprint IMPORTED GLOBAL)
    set_target_properties(rb_blitz_fingerprint PROPERTIES
        IMPORTED_LOCATION "${RBBLITZ_HOST_BUILD_DIR}/rb_blitz_fingerprint${RBBLITZ_HOST_TOOL_SUFFIX}")
else()
add_executable(rb_blitz_fingerprint
    tools/fingerprint_check.cpp
    src/util/sha256.cpp
    src/util/game_fingerprint.cpp
)
target_include_directories(rb_blitz_fingerprint PRIVATE src)
endif()

# The header is generated, so it is built rather than committed; it lands in
# generated/, whose reproducible outputs are all ignored.
add_custom_command(
    OUTPUT "${RBBLITZ_EXPECTED_HEADER}"
    COMMAND $<TARGET_FILE:rb_blitz_fingerprint>
            --fingerprints "${RBBLITZ_FINGERPRINT_FILE}"
            --emit-header "${RBBLITZ_EXPECTED_HEADER}"
            --quiet
    DEPENDS rb_blitz_fingerprint "${RBBLITZ_FINGERPRINT_FILE}"
    COMMENT "Emitting expected game fingerprint header"
    VERBATIM
)

# src/rb_blitz_app.h includes the header above to report the boot identity, so
# both the source and the generated header belong to the host target. Listing the
# header as a source is what makes CMake generate it before compiling.
target_sources(rb_blitz PRIVATE
    src/util/sha256.cpp
    "${RBBLITZ_EXPECTED_HEADER}"
)

set(RBBLITZ_FINGERPRINT_GATE_ARGS
    --fingerprints "${RBBLITZ_FINGERPRINT_FILE}"
    --root "${RBBLITZ_GAME_DIR}"
    --check
)
if(RBBLITZ_ALLOW_MODIFIED_GAME_DATA)
    list(APPEND RBBLITZ_FINGERPRINT_GATE_ARGS --allow-mismatch)
endif()

add_custom_target(rb_blitz_fingerprint_gate
    COMMAND $<TARGET_FILE:rb_blitz_fingerprint> ${RBBLITZ_FINGERPRINT_GATE_ARGS}
    DEPENDS rb_blitz_fingerprint
    COMMENT "Checking game data against config/game_fingerprints.toml"
    USES_TERMINAL
    VERBATIM
)
add_dependencies(rb_blitz_codegen rb_blitz_fingerprint_gate)

# Frozen toolchain
#
# config/toolchain.toml records the compiler, CMake, Ninja, MSVC toolset, Windows
# SDK and SDK pin this project is built with, and this gate compares the machine
# against it before codegen - the same shape as the game-data gate above, and for
# the same reason: the knowledge of "what works here" used to live in this build
# tree's CMakeCache.txt, which no other machine has. docs/tech-guides/toolchain.md is the prose
# half; src/util/toolchain_pin.h is the parser and the comparison, covered by
# tests/toolchain_tests.cpp.
#
# A component below its recorded minimum stops the build. Other version
# differences are reported and builds continue, because the frozen set is what
# the last acceptance run was measured with rather than a wall in front of the next
# developer. The two switches exist for the releases-and-contributors split:
# -DRBBLITZ_STRICT_TOOLCHAIN=ON refuses every deviation (a release build that wants
# the frozen set or nothing) and -DRBBLITZ_ALLOW_OTHER_TOOLCHAIN=ON accepts every
# one (report and build).
option(RBBLITZ_STRICT_TOOLCHAIN
    "Refuse to build unless the toolchain matches config/toolchain.toml exactly" OFF)
option(RBBLITZ_ALLOW_OTHER_TOOLCHAIN
    "Report a toolchain that is not the frozen one, but never fail the build" OFF)

if(RBBLITZ_XBOX_UWP)
    set(RBBLITZ_TOOLCHAIN_RECORD "toolchain-xbox-uwp-amd64.toml")
    set(RBBLITZ_TOOLCHAIN_TARGET "xbox-uwp-amd64")
elseif(WIN32)
    set(RBBLITZ_TOOLCHAIN_RECORD "toolchain.toml")
    set(RBBLITZ_TOOLCHAIN_TARGET "win-amd64")
elseif(RBBLITZ_IOS)
    set(RBBLITZ_TOOLCHAIN_RECORD "toolchain-ios-arm64.toml")
    set(RBBLITZ_TOOLCHAIN_TARGET "ios-arm64")
elseif(ANDROID)
    if(CMAKE_ANDROID_ARCH_ABI STREQUAL "arm64-v8a")
        set(RBBLITZ_TOOLCHAIN_TARGET "android-arm64")
    elseif(CMAKE_ANDROID_ARCH_ABI STREQUAL "x86_64")
        set(RBBLITZ_TOOLCHAIN_TARGET "android-amd64")
    else()
        message(FATAL_ERROR "Unsupported Android ABI ${CMAKE_ANDROID_ARCH_ABI}")
    endif()
    set(RBBLITZ_TOOLCHAIN_RECORD "toolchain-${RBBLITZ_TOOLCHAIN_TARGET}.toml")
elseif(APPLE)
    if(CMAKE_OSX_ARCHITECTURES STREQUAL "arm64")
        set(RBBLITZ_TOOLCHAIN_RECORD "toolchain-mac-arm64.toml")
        set(RBBLITZ_TOOLCHAIN_TARGET "mac-arm64")
    elseif(CMAKE_OSX_ARCHITECTURES STREQUAL "x86_64")
        set(RBBLITZ_TOOLCHAIN_RECORD "toolchain-mac-amd64.toml")
        set(RBBLITZ_TOOLCHAIN_TARGET "mac-amd64")
    else()
        message(FATAL_ERROR "Select one macOS architecture for the toolchain record")
    endif()
elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$")
    set(RBBLITZ_TOOLCHAIN_RECORD "toolchain-linux-amd64.toml")
    set(RBBLITZ_TOOLCHAIN_TARGET "linux-amd64")
else()
    message(FATAL_ERROR "No toolchain record for ${CMAKE_SYSTEM_NAME}/${CMAKE_SYSTEM_PROCESSOR}")
endif()
set(RBBLITZ_TOOLCHAIN_FILE "${CMAKE_CURRENT_SOURCE_DIR}/config/${RBBLITZ_TOOLCHAIN_RECORD}")
# Host tools and device builds share guest sources, but must retain their own stamps.
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(RBBLITZ_TOOLCHAIN_HEADER "${CMAKE_CURRENT_BINARY_DIR}/generated/toolchain_build.h")
target_include_directories(rb_blitz BEFORE PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")

if(RBBLITZ_IOS OR RBBLITZ_XBOX_UWP OR ANDROID)
    add_executable(rb_blitz_toolchain IMPORTED GLOBAL)
    set_target_properties(rb_blitz_toolchain PROPERTIES
        IMPORTED_LOCATION "${RBBLITZ_HOST_BUILD_DIR}/rb_blitz_toolchain${RBBLITZ_HOST_TOOL_SUFFIX}")
else()
add_executable(rb_blitz_toolchain
    tools/toolchain_check.cpp
    src/util/toolchain_pin.cpp
)
target_include_directories(rb_blitz_toolchain PRIVATE src)
endif()

set(RBBLITZ_TOOLCHAIN_PROBE_ARGS
    --project-dir "${CMAKE_CURRENT_SOURCE_DIR}"
    --pin "${RBBLITZ_TOOLCHAIN_FILE}"
    --target "${RBBLITZ_TOOLCHAIN_TARGET}"
    --cxx "${CMAKE_CXX_COMPILER}"
    --cmake "${CMAKE_COMMAND}"
    --ninja "${CMAKE_MAKE_PROGRAM}"
    --sdk-dir "${REXSDK_DIR}"
)
if(RBBLITZ_ALLOW_OTHER_TOOLCHAIN)
    list(APPEND RBBLITZ_TOOLCHAIN_PROBE_ARGS --allow-other-toolchain)
endif()
set(RBBLITZ_TOOLCHAIN_GATE_ARGS ${RBBLITZ_TOOLCHAIN_PROBE_ARGS})
if(RBBLITZ_STRICT_TOOLCHAIN)
    list(APPEND RBBLITZ_TOOLCHAIN_GATE_ARGS --strict)
endif()

# The stamp the binary reports at boot. Generated rather than configured, because
# what it records is what the probes above found on this machine, not the record in
# the .toml - a binary built off the frozen set says so in its own log.
add_custom_command(
    OUTPUT "${RBBLITZ_TOOLCHAIN_HEADER}"
    COMMAND $<TARGET_FILE:rb_blitz_toolchain> --emit-header "${RBBLITZ_TOOLCHAIN_HEADER}"
            ${RBBLITZ_TOOLCHAIN_PROBE_ARGS}
    DEPENDS rb_blitz_toolchain "${RBBLITZ_TOOLCHAIN_FILE}"
    COMMENT "Emitting the toolchain boot stamp"
    VERBATIM
)
target_sources(rb_blitz PRIVATE "${RBBLITZ_TOOLCHAIN_HEADER}")

add_custom_target(rb_blitz_toolchain_gate
    COMMAND $<TARGET_FILE:rb_blitz_toolchain> --check ${RBBLITZ_TOOLCHAIN_GATE_ARGS}
    DEPENDS rb_blitz_toolchain
    COMMENT "Checking the toolchain against config/toolchain.toml"
    USES_TERMINAL
    VERBATIM
)
add_dependencies(rb_blitz_codegen rb_blitz_toolchain_gate)

# Host unit tests. Dependency-free (tests/check.h) because the SDK vendors catch2
# as an uninitialised submodule, and SDK-free so they run without booting the game
# - see docs/tech-guides/build-and-run.md. `cmake --build <build dir>; ctest` runs them.
include(CTest)

# P2's offline local-asset resolver hashes guest bytes with the same SDK XXH3
# implementation as both graphics backends. It never launches the guest.
add_executable(rb_blitz_shader_microcode_hash tools/shader_microcode_hash.cpp)
target_link_libraries(rb_blitz_shader_microcode_hash PRIVATE xxHash::xxhash)

if(BUILD_TESTING)
    if(REXGLUE_USE_VULKAN)
        add_executable(rb_blitz_scaled_resolve_segments_tests tests/scaled_resolve_segments_tests.cpp)
        target_include_directories(rb_blitz_scaled_resolve_segments_tests PRIVATE tests "${REXSDK_DIR}/src")
        add_test(NAME scaled_resolve_segments COMMAND rb_blitz_scaled_resolve_segments_tests)
        add_executable(rb_blitz_vulkan_resolve_scale_tests tests/vulkan_resolve_scale_tests.cpp)
        target_include_directories(rb_blitz_vulkan_resolve_scale_tests PRIVATE tests "${REXSDK_DIR}/src")
        add_test(NAME vulkan_resolve_scale COMMAND rb_blitz_vulkan_resolve_scale_tests)
        add_executable(rb_blitz_vulkan_framebuffer_msaa_tests tests/vulkan_framebuffer_msaa_tests.cpp)
        target_include_directories(rb_blitz_vulkan_framebuffer_msaa_tests PRIVATE tests "${REXSDK_DIR}/src")
        target_link_libraries(rb_blitz_vulkan_framebuffer_msaa_tests PRIVATE Vulkan::Headers)
        add_test(NAME vulkan_framebuffer_msaa COMMAND rb_blitz_vulkan_framebuffer_msaa_tests)
        if(APPLE)
            add_executable(rb_blitz_scaled_resolve_native_tests tests/scaled_resolve_native_tests.cpp)
            target_include_directories(rb_blitz_scaled_resolve_native_tests PRIVATE tests "${REXSDK_DIR}/src")
            target_link_libraries(rb_blitz_scaled_resolve_native_tests PRIVATE rex::sdk Vulkan::Vulkan Vulkan::Headers)
            rexglue_configure_target(rb_blitz_scaled_resolve_native_tests)
            set_property(TARGET rb_blitz_scaled_resolve_native_tests APPEND PROPERTY
                INSTALL_RPATH "@executable_path/vulkan/lib")
            add_test(NAME scaled_resolve_native COMMAND rb_blitz_scaled_resolve_native_tests)
            add_test(NAME scaled_resolve_native_async COMMAND rb_blitz_scaled_resolve_native_tests)
            set_tests_properties(scaled_resolve_native scaled_resolve_native_async
                PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60)
            set_tests_properties(scaled_resolve_native PROPERTIES
                ENVIRONMENT "VK_ICD_FILENAMES=$<TARGET_FILE_DIR:rb_blitz_scaled_resolve_native_tests>/vulkan/share/vulkan/icd.d/MoltenVK_icd.json;MVK_CONFIG_SYNCHRONOUS_QUEUE_SUBMITS=1")
            set_tests_properties(scaled_resolve_native_async PROPERTIES
                ENVIRONMENT "VK_ICD_FILENAMES=$<TARGET_FILE_DIR:rb_blitz_scaled_resolve_native_tests>/vulkan/share/vulkan/icd.d/MoltenVK_icd.json;MVK_CONFIG_SYNCHRONOUS_QUEUE_SUBMITS=0")
            target_compile_definitions(rb_blitz_vulkan_resolve_scale_tests PRIVATE RBBLITZ_RESOLVE_NATIVE_TEST)
            target_link_libraries(rb_blitz_vulkan_resolve_scale_tests PRIVATE rex::sdk Vulkan::Vulkan Vulkan::Headers)
            rexglue_configure_target(rb_blitz_vulkan_resolve_scale_tests)
            set_property(TARGET rb_blitz_vulkan_resolve_scale_tests APPEND PROPERTY
                INSTALL_RPATH "@executable_path/vulkan/lib")
            add_test(NAME vulkan_resolve_scale_native COMMAND rb_blitz_vulkan_resolve_scale_tests --native)
            set_tests_properties(vulkan_resolve_scale_native PROPERTIES TIMEOUT 30
                ENVIRONMENT "VK_ICD_FILENAMES=$<TARGET_FILE_DIR:rb_blitz_vulkan_resolve_scale_tests>/vulkan/share/vulkan/icd.d/MoltenVK_icd.json")
        endif()
    endif()
    if(TARGET rexgpu-xenos-base)
        find_package(Threads REQUIRED)
        add_executable(rb_blitz_shared_memory_snapshot_tests tests/shared_memory_snapshot_tests.cpp)
        target_include_directories(rb_blitz_shared_memory_snapshot_tests PRIVATE tests "${REXSDK_DIR}/src")
        add_test(NAME shared_memory_snapshot COMMAND rb_blitz_shared_memory_snapshot_tests)
        add_executable(rb_blitz_pipeline_compilation_priority_tests tests/pipeline_compilation_priority_tests.cpp)
        target_include_directories(rb_blitz_pipeline_compilation_priority_tests PRIVATE tests "${REXSDK_DIR}/src")
        add_test(NAME pipeline_compilation_priority COMMAND rb_blitz_pipeline_compilation_priority_tests)
        set_tests_properties(pipeline_compilation_priority PROPERTIES TIMEOUT 10)
        target_link_libraries(rb_blitz_pipeline_compilation_priority_tests PRIVATE Threads::Threads)
        add_executable(rb_blitz_gpu_memory_retention_tests tests/gpu_memory_retention_tests.cpp
            "${REXSDK_DIR}/src/gpu/xenos/host/graphics_upload_buffer_pool.cpp")
        target_include_directories(rb_blitz_gpu_memory_retention_tests PRIVATE tests "${REXSDK_DIR}/src")
        target_compile_definitions(rb_blitz_gpu_memory_retention_tests PRIVATE REX_GPU_XENOS_STATIC)
        target_link_libraries(rb_blitz_gpu_memory_retention_tests PRIVATE rex::base)
        add_test(NAME gpu_memory_retention COMMAND rb_blitz_gpu_memory_retention_tests)
    endif()
    add_executable(rb_blitz_ios_lifecycle_tests tests/ios_lifecycle_tests.cpp)
    target_include_directories(rb_blitz_ios_lifecycle_tests PRIVATE src tests)
    target_link_libraries(rb_blitz_ios_lifecycle_tests PRIVATE rex::base)
    add_test(NAME ios_lifecycle COMMAND rb_blitz_ios_lifecycle_tests)
    set_tests_properties(ios_lifecycle PROPERTIES TIMEOUT 10)

    add_executable(rb_blitz_touch_gestures_tests tests/touch_gestures_tests.cpp
        src/input/touch_gestures.cpp)
    target_include_directories(rb_blitz_touch_gestures_tests PRIVATE src tests)
    add_test(NAME touch_gestures COMMAND rb_blitz_touch_gestures_tests)
    if(APPLE)
        add_executable(rb_blitz_apple_worker_priority_tests tests/apple_worker_priority_tests.cpp)
        target_include_directories(rb_blitz_apple_worker_priority_tests PRIVATE tests)
        target_link_libraries(rb_blitz_apple_worker_priority_tests PRIVATE rex::base)
        add_test(NAME apple_worker_priority COMMAND rb_blitz_apple_worker_priority_tests)
        set_tests_properties(apple_worker_priority PROPERTIES TIMEOUT 10)
        add_executable(rb_blitz_posix_exception_forwarding_tests tests/posix_exception_forwarding_tests.cpp)
        target_include_directories(rb_blitz_posix_exception_forwarding_tests PRIVATE tests)
        target_link_libraries(rb_blitz_posix_exception_forwarding_tests PRIVATE rex::base)
        add_test(NAME posix_exception_forwarding COMMAND rb_blitz_posix_exception_forwarding_tests)
        set_tests_properties(posix_exception_forwarding PROPERTIES TIMEOUT 20)

        add_executable(rb_blitz_metal_surface_tests tests/metal_surface_tests.mm
            "${REXSDK_DIR}/src/gpu/xenos/host/metal_surface.mm")
        target_include_directories(rb_blitz_metal_surface_tests PRIVATE tests "${REXSDK_DIR}/src")
        target_link_libraries(rb_blitz_metal_surface_tests PRIVATE rex::sdk "-framework QuartzCore")
        add_test(NAME metal_surface COMMAND rb_blitz_metal_surface_tests)
        if(TARGET rexgpu-xenos-base)
            add_executable(rb_blitz_presenter_paint_recovery_tests tests/presenter_paint_recovery_tests.cpp)
            target_include_directories(rb_blitz_presenter_paint_recovery_tests PRIVATE tests "${REXSDK_DIR}/src")
            target_compile_definitions(rb_blitz_presenter_paint_recovery_tests PRIVATE REX_GPU_XENOS_STATIC)
            target_link_libraries(rb_blitz_presenter_paint_recovery_tests PRIVATE rex::sdk rexgpu-xenos-base)
            add_test(NAME presenter_paint_recovery COMMAND rb_blitz_presenter_paint_recovery_tests)
        else()
            add_test(NAME presenter_paint_recovery COMMAND ${CMAKE_COMMAND} -E echo
                "Requires source SDK build: private presenter regression")
            set_tests_properties(presenter_paint_recovery PROPERTIES SKIP_REGULAR_EXPRESSION "Requires source SDK build")
        endif()
        if(REXGLUE_USE_VULKAN)
            add_executable(rb_blitz_moltenvk_drawable_lifetime_tests tests/moltenvk_drawable_lifetime_tests.mm)
            target_include_directories(rb_blitz_moltenvk_drawable_lifetime_tests PRIVATE tests
                "${REXGLUE_VULKAN_SOURCE_ROOT}/moltenvk/MoltenVK/MoltenVK/Utility")
            target_link_libraries(rb_blitz_moltenvk_drawable_lifetime_tests PRIVATE "-framework Foundation")
            add_test(NAME moltenvk_drawable_lifetime COMMAND rb_blitz_moltenvk_drawable_lifetime_tests)
            set_tests_properties(moltenvk_drawable_lifetime PROPERTIES TIMEOUT 20)

            if(TARGET rex-vma)
                add_executable(rb_blitz_apple_gpu_allocator_tests tests/apple_gpu_allocator_tests.cpp)
                target_include_directories(rb_blitz_apple_gpu_allocator_tests PRIVATE tests "${REXSDK_DIR}/src")
                target_link_libraries(rb_blitz_apple_gpu_allocator_tests PRIVATE rex-vma Vulkan::Vulkan Vulkan::Headers)
                add_test(NAME apple_gpu_allocator COMMAND rb_blitz_apple_gpu_allocator_tests)
                set_tests_properties(apple_gpu_allocator PROPERTIES TIMEOUT 60
                    ENVIRONMENT "VK_ICD_FILENAMES=${CMAKE_BINARY_DIR}/vulkan/share/vulkan/icd.d/MoltenVK_icd.json")
            endif()

            add_executable(rb_blitz_moltenvk_queue_policy_tests
                tests/moltenvk_queue_policy_tests.cpp
                "${REXSDK_DIR}/src/gpu/xenos/host/vulkan/vulkan_moltenvk.cpp")
            target_include_directories(rb_blitz_moltenvk_queue_policy_tests PRIVATE
                "${REXSDK_DIR}/src/gpu/xenos/host/vulkan")
            target_link_libraries(rb_blitz_moltenvk_queue_policy_tests PRIVATE rex::base)
            add_test(NAME moltenvk_queue_policy COMMAND rb_blitz_moltenvk_queue_policy_tests)

            add_executable(rb_blitz_vulkan_fragment_gradient_tests
                tests/vulkan_fragment_gradient_tests.cpp
                "${REXSDK_DIR}/src/gpu/xenos/pipeline/shader/spirv_builder.cpp"
                "${REXSDK_DIR}/thirdparty/glslang/StandAlone/ResourceLimits.cpp")
            target_include_directories(rb_blitz_vulkan_fragment_gradient_tests PRIVATE
                "${REXSDK_DIR}/include" "${REXSDK_DIR}/src" "${REXSDK_DIR}/thirdparty/glslang")
            target_link_libraries(rb_blitz_vulkan_fragment_gradient_tests PRIVATE
                rex::sdk Vulkan::Vulkan Vulkan::Headers glslang::SPIRV glslang)
            rexglue_configure_target(rb_blitz_vulkan_fragment_gradient_tests)
            add_test(NAME vulkan_fragment_gradient COMMAND rb_blitz_vulkan_fragment_gradient_tests)
            add_test(NAME vulkan_fragment_gradient_async COMMAND rb_blitz_vulkan_fragment_gradient_tests)
            set_tests_properties(vulkan_fragment_gradient PROPERTIES SKIP_RETURN_CODE 77
                ENVIRONMENT "VK_ICD_FILENAMES=$<TARGET_FILE_DIR:rb_blitz_vulkan_fragment_gradient_tests>/vulkan/share/vulkan/icd.d/MoltenVK_icd.json;MVK_CONFIG_SYNCHRONOUS_QUEUE_SUBMITS=1")
            set_tests_properties(vulkan_fragment_gradient_async PROPERTIES SKIP_RETURN_CODE 77
                ENVIRONMENT "VK_ICD_FILENAMES=$<TARGET_FILE_DIR:rb_blitz_vulkan_fragment_gradient_tests>/vulkan/share/vulkan/icd.d/MoltenVK_icd.json;MVK_CONFIG_SYNCHRONOUS_QUEUE_SUBMITS=0")
        endif()
        add_executable(rb_blitz_guest_memory_tests tests/guest_memory_tests.cpp)
        target_include_directories(rb_blitz_guest_memory_tests PRIVATE src)
        target_link_libraries(rb_blitz_guest_memory_tests PRIVATE rex::sdk)
        add_test(NAME guest_memory COMMAND rb_blitz_guest_memory_tests)
        add_executable(rb_blitz_crash_diagnostics_posix_tests
            tests/crash_diagnostics_posix_tests.cpp src/platform/crash_diagnostics.cpp)
        target_include_directories(rb_blitz_crash_diagnostics_posix_tests PRIVATE src)
        add_test(NAME crash_diagnostics_posix COMMAND rb_blitz_crash_diagnostics_posix_tests)
    endif()
    add_executable(rb_blitz_notifications_tests
        tests/notifications_tests.cpp
        src/store/store_catalogue_status.cpp
        src/store/store_search.cpp
        src/store/store_settings.cpp
        src/store/rhythmverse_client.cpp)
    target_include_directories(rb_blitz_notifications_tests PRIVATE
        src "${REXSDK_DIR}/thirdparty/inja/third_party/include")
    add_test(NAME notifications COMMAND rb_blitz_notifications_tests)

    add_executable(rb_blitz_messages_update_tests
        tests/messages_update_tests.cpp src/messages/messages_update.cpp)
    target_include_directories(rb_blitz_messages_update_tests PRIVATE src)
    add_test(NAME messages_update COMMAND rb_blitz_messages_update_tests)
    add_executable(rb_blitz_messages_guest_tests tests/messages_guest_tests.cpp)
    target_include_directories(rb_blitz_messages_guest_tests PRIVATE src)
    add_test(NAME messages_guest COMMAND rb_blitz_messages_guest_tests)
    add_executable(rb_blitz_messages_feed_tests
        tests/messages_feed_tests.cpp
        src/messages/messages_api.cpp
        src/messages/messages_cache.cpp
        src/messages/messages_service.cpp)
    target_include_directories(rb_blitz_messages_feed_tests PRIVATE src
        "${REXSDK_DIR}/thirdparty/inja/third_party/include")
    add_test(NAME messages_feed COMMAND rb_blitz_messages_feed_tests "${CMAKE_CURRENT_BINARY_DIR}")
    find_package(Python3 3.11 COMPONENTS Interpreter REQUIRED)
    add_test(NAME dev_commands
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/dev_commands_tests.py")
    if(WIN32)
        add_test(NAME dev_windows
            COMMAND powershell -NoProfile -ExecutionPolicy Bypass -File
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/dev_windows_tests.ps1")
    endif()
    if(WIN32)
        # Set the inherited Windows error mode before a payload test starts, so even
        # faults during startup end in CTest's log instead of opening a desktop dialog.
        add_executable(rb_blitz_windows_test_runner tests/windows_test_runner.cpp)
        add_executable(rb_blitz_image_decode_tests tests/image_decode_wic_tests.cpp
            src/platform/image_decode_wic.cpp)
        target_include_directories(rb_blitz_image_decode_tests PRIVATE src tests)
        target_compile_definitions(rb_blitz_image_decode_tests PRIVATE NOMINMAX)
        target_link_libraries(rb_blitz_image_decode_tests PRIVATE windowscodecs ole32)
        add_test(NAME image_decode COMMAND rb_blitz_windows_test_runner
            $<TARGET_FILE:rb_blitz_image_decode_tests>)
    endif()
    include(tests/preparation_settings_registry.cmake)
    add_executable(rb_blitz_runtime_symbol_tests tests/runtime_symbol_tests.cpp
        src/platform/runtime_symbol.cpp)
    target_include_directories(rb_blitz_runtime_symbol_tests PRIVATE src)
    target_link_libraries(rb_blitz_runtime_symbol_tests PRIVATE rex::sdk ${CMAKE_DL_LIBS})
    set_target_properties(rb_blitz_runtime_symbol_tests PROPERTIES ENABLE_EXPORTS ON)
    rexglue_configure_target(rb_blitz_runtime_symbol_tests)
    add_test(NAME runtime_symbol COMMAND rb_blitz_runtime_symbol_tests)

    function(add_payload_test name target)
        if(WIN32)
            add_test(NAME ${name} COMMAND rb_blitz_windows_test_runner $<TARGET_FILE:${target}> ${ARGN})
        else()
            add_test(NAME ${name} COMMAND ${target} ${ARGN})
        endif()
    endfunction()
    if(TARGET rexgpu-xenos-base)
        add_executable(rb_blitz_pm4_capture_tests tests/pm4_capture_tests.cpp)
        target_include_directories(rb_blitz_pm4_capture_tests PRIVATE tests "${REXSDK_DIR}/src")
        target_link_libraries(rb_blitz_pm4_capture_tests PRIVATE rex::base)
        add_payload_test(pm4_capture rb_blitz_pm4_capture_tests)
        set_tests_properties(pm4_capture PROPERTIES TIMEOUT 15)
    endif()
    # Exercise the keyboard modal's production ownership/navigation rules without
    # booting the game, opening a window, or synthesizing controller input.
    add_executable(rb_blitz_keyboard_controller_tests tests/keyboard_controller_tests.cpp)
    target_include_directories(rb_blitz_keyboard_controller_tests PRIVATE "${REXSDK_DIR}/include")
    target_link_libraries(rb_blitz_keyboard_controller_tests PRIVATE rex::base)
    add_test(NAME keyboard_controller COMMAND rb_blitz_keyboard_controller_tests)
    add_executable(rb_blitz_android_font_tests tests/android_font_tests.cpp)
    target_include_directories(rb_blitz_android_font_tests PRIVATE src)
    target_link_libraries(rb_blitz_android_font_tests PRIVATE rex::base)
    add_payload_test(android_font rb_blitz_android_font_tests
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/android")
    if(APPLE)
        add_executable(rb_blitz_apple_font_tests tests/apple_font_tests.cpp src/ui/apple_font.cpp)
        target_include_directories(rb_blitz_apple_font_tests PRIVATE src)
        target_link_libraries(rb_blitz_apple_font_tests PRIVATE rex::base "-framework CoreText" "-framework CoreFoundation")
        add_test(NAME apple_font COMMAND rb_blitz_apple_font_tests)
    endif()
    # Exercise the SDK's selected public input services with a virtual physical pad.
    add_executable(rb_blitz_keyboard_controller_driver_tests
        tests/keyboard_controller_driver_tests.cpp)
    target_link_libraries(rb_blitz_keyboard_controller_driver_tests PRIVATE rex::sdk SDL3::SDL3)
    add_test(NAME keyboard_controller_driver COMMAND rb_blitz_keyboard_controller_driver_tests)
    add_test(NAME shader_asset_resolver
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/shader_asset_resolver_tests.py"
                --hash-helper $<TARGET_FILE:rb_blitz_shader_microcode_hash>)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/game/default.xex" AND
       EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/game/gen/main_xbox.hdr")
        add_test(NAME shader_asset_resolver_retail
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/shader_asset_resolver_tests.py"
                    --hash-helper $<TARGET_FILE:rb_blitz_shader_microcode_hash>
                    --installation "${CMAKE_CURRENT_SOURCE_DIR}/game")
        if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/game/ultimate/gen/patch_xbox.hdr")
            add_test(NAME shader_asset_resolver_ultimate
                COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/shader_asset_resolver_tests.py"
                        --hash-helper $<TARGET_FILE:rb_blitz_shader_microcode_hash>
                        --installation "${CMAKE_CURRENT_SOURCE_DIR}/game"
                        --effective-overlay-root "${CMAKE_CURRENT_SOURCE_DIR}/game/ultimate")
        endif()
    endif()
    # P3's offline pipeline recipe catalogue: reads the renderer's normalized
    # .xpso stores, validates every record with the same SDK XXH3 helper,
    # deduplicates/merges them with provenance and checks the referenced shader
    # identities against P2's resolver or a resolver index.
    add_test(NAME shader_pipeline_catalogue
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/shader_pipeline_catalogue_tests.py"
                --hash-helper $<TARGET_FILE:rb_blitz_shader_microcode_hash>)
    # P8's acceptance checker: a row's verdict must follow its evidence. Synthetic
    # logs only, so the matrix's rules are pinned without a run or a GPU.
    add_test(NAME shader_cache_p8_tools
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/shader_cache_p8_tools_tests.py")
    add_test(NAME preparation_payload
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/preparation_payload_tests.py")
    if(WIN32)
        add_test(NAME diagnostic_collection
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/diagnostic_collection_tests.py")
        add_test(NAME acceptance_song_log
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/acceptance_song_log_tests.py")
    endif()
    add_test(NAME shader_cache_trace_tools
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/shader_cache_trace_tools_tests.py")
    add_test(NAME matched_performance_tools
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/matched_performance_tools_tests.py")
    add_test(NAME presented_guest_frames
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/presented_guest_frames_tests.py")
    add_test(NAME xex_key_source_tools
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/xex_key_source_tests.py")
    add_test(NAME shader_coverage_tools
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/shader_coverage_tools_tests.py"
                --hash-helper $<TARGET_FILE:rb_blitz_shader_microcode_hash>
                --collector $<TARGET_FILE:rb_blitz_shader_coverage_tests>)
    add_test(NAME shader_run_candidate
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/shader_run_candidate_tests.py"
                --hash-helper $<TARGET_FILE:rb_blitz_shader_microcode_hash>)
    add_executable(rb_blitz_loading_record_inspect tools/loading_record_inspect.cpp
        src/ui/dtb_author.cpp src/ui/menu_options.cpp)
    target_include_directories(rb_blitz_loading_record_inspect PRIVATE src)

    add_executable(rb_blitz_load_guard_tests tests/load_guard_tests.cpp src/loading/load_guard.cpp)
    target_include_directories(rb_blitz_load_guard_tests PRIVATE src tests)
    add_test(NAME load_guard COMMAND rb_blitz_load_guard_tests)

    add_executable(rb_blitz_load_trace_tests tests/load_trace_tests.cpp src/loading/load_trace.cpp
        src/settings/runtime_settings.cpp)
    target_include_directories(rb_blitz_load_trace_tests PRIVATE src tests)
    target_link_libraries(rb_blitz_load_trace_tests PRIVATE rex::sdk)
    add_test(NAME load_trace COMMAND rb_blitz_load_trace_tests)

    add_executable(rb_blitz_shader_compile_trace_tests tests/shader_compile_trace_tests.cpp)
    target_link_libraries(rb_blitz_shader_compile_trace_tests PRIVATE rex::sdk)
    add_test(NAME shader_compile_trace_default COMMAND rb_blitz_shader_compile_trace_tests)
    add_test(NAME shader_compile_trace_enabled COMMAND rb_blitz_shader_compile_trace_tests enabled)
    add_test(NAME shader_compile_trace_disabled COMMAND rb_blitz_shader_compile_trace_tests disabled)

    # Exercise the SDK's real unlock/save/reload path without launching the game.
    add_executable(rb_blitz_achievement_persistence_tests tests/achievement_persistence_tests.cpp)
    target_link_libraries(rb_blitz_achievement_persistence_tests PRIVATE rex::sdk)
    add_test(NAME achievement_persistence COMMAND rb_blitz_achievement_persistence_tests)

    add_executable(rb_blitz_achievement_navigation_tests tests/achievement_navigation_tests.cpp)
    target_include_directories(rb_blitz_achievement_navigation_tests PRIVATE src tests)
    add_test(NAME achievement_navigation COMMAND rb_blitz_achievement_navigation_tests)

    # Shader-storage preload accounting and the blocking barrier, the component
    # both backends use (rexglue-sdk/include/rex/graphics/pipeline_preload.h).
    # Header-only, and exercised with real threads rather than a copied model.
    add_executable(rb_blitz_pipeline_preload_tests tests/pipeline_preload_tests.cpp)
    target_link_libraries(rb_blitz_pipeline_preload_tests PRIVATE rex::base)
    if(WIN32)
        target_link_libraries(rb_blitz_pipeline_preload_tests PRIVATE ws2_32)
    endif()
    add_test(NAME pipeline_preload COMMAND rb_blitz_pipeline_preload_tests)

    add_executable(rb_blitz_pipeline_completion_queue_tests tests/pipeline_completion_queue_tests.cpp)
    target_include_directories(rb_blitz_pipeline_completion_queue_tests PRIVATE "${REXSDK_DIR}/include")
    add_test(NAME pipeline_completion_queue COMMAND rb_blitz_pipeline_completion_queue_tests)

    add_executable(rb_blitz_shader_coverage_tests tests/shader_coverage_tests.cpp
        src/graphics/shader_coverage.cpp src/util/sha256.cpp)
    target_include_directories(rb_blitz_shader_coverage_tests PRIVATE src
        "${REXSDK_DIR}/thirdparty/inja/third_party/include")
    target_link_libraries(rb_blitz_shader_coverage_tests PRIVATE xxhash)
    add_test(NAME shader_coverage COMMAND rb_blitz_shader_coverage_tests)
    add_executable(rb_blitz_session_logs_tests tests/session_logs_tests.cpp src/diag/session_logs.cpp)
    target_include_directories(rb_blitz_session_logs_tests PRIVATE src tests)
    add_test(NAME session_logs COMMAND rb_blitz_session_logs_tests)

    add_executable(rb_blitz_exit_deadline_fixture tests/exit_deadline_fixture.cpp
        src/platform/exit_deadline.cpp)
    target_include_directories(rb_blitz_exit_deadline_fixture PRIVATE src)
    if(WIN32)
        set(exit_deadline_launcher "$<TARGET_FILE:rb_blitz_windows_test_runner>")
    else()
        set(exit_deadline_launcher "")
    endif()
    add_test(NAME exit_deadline COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/exit_deadline_tests.py"
        "$<TARGET_FILE:rb_blitz_exit_deadline_fixture>" "${exit_deadline_launcher}")
    set_tests_properties(exit_deadline PROPERTIES TIMEOUT 20)

    # P4: the cancellable graphics-preparation lifecycle both backends drive
    # from the command processor thread (rexglue-sdk/include/rex/graphics/
    # graphics_preparation.h). Header-only, real threads and real waits, so the
    # ordering rules the plan states are pinned without a GPU or a boot.
    add_executable(rb_blitz_graphics_preparation_tests tests/graphics_preparation_tests.cpp)
    target_link_libraries(rb_blitz_graphics_preparation_tests PRIVATE rex::base)
    if(WIN32)
        target_link_libraries(rb_blitz_graphics_preparation_tests PRIVATE ws2_32)
    endif()
    add_test(NAME graphics_preparation COMMAND rb_blitz_graphics_preparation_tests)
    add_executable(rb_blitz_audio_stability_tests tests/audio_stability_tests.cpp)
    target_include_directories(rb_blitz_audio_stability_tests PRIVATE src "${REXSDK_DIR}/src")
    target_link_libraries(rb_blitz_audio_stability_tests PRIVATE rex::sdk)
    add_test(NAME audio_stability COMMAND rb_blitz_audio_stability_tests)
    add_executable(rb_blitz_shared_memory_upload_hazards_tests
        tests/shared_memory_upload_hazards_tests.cpp)
    target_include_directories(rb_blitz_shared_memory_upload_hazards_tests PRIVATE
        "${REXSDK_DIR}/include")
    add_test(NAME shared_memory_upload_hazards COMMAND rb_blitz_shared_memory_upload_hazards_tests)
    add_executable(rb_blitz_preparation_assets_tests
        tests/preparation_assets_tests.cpp src/graphics/preparation_assets.cpp
        src/graphics/preparation_state.cpp
        src/settings/ultimate_adapter.cpp src/ui/dtb_author.cpp src/ui/menu_options.cpp)
    target_include_directories(rb_blitz_preparation_assets_tests PRIVATE src
        "${REXSDK_DIR}/thirdparty/inja/third_party/include")
    target_link_libraries(rb_blitz_preparation_assets_tests PRIVATE xxhash)
    add_test(NAME preparation_assets COMMAND rb_blitz_preparation_assets_tests)

    # P7: the persistent preparation ledger - which reusable layer is still
    # valid, and what the last attempt achieved. SDK-free, so the invalidation
    # rules are pinned with real files and no boot.
    add_executable(rb_blitz_preparation_state_tests
        tests/preparation_state_tests.cpp src/graphics/preparation_state.cpp)
    target_include_directories(rb_blitz_preparation_state_tests PRIVATE src
        "${REXSDK_DIR}/thirdparty/inja/third_party/include")
    target_link_libraries(rb_blitz_preparation_state_tests PRIVATE xxhash)
    add_test(NAME preparation_state COMMAND rb_blitz_preparation_state_tests)

    # P5: the driver-specific layer both backends persist beside the shareable
    # recipes (rexglue-sdk/include/rex/graphics/native_pipeline_cache.h). Header
    # only; the cases use a real scratch directory, so atomic replacement, the
    # identity check and the bounds are pinned without a GPU or a boot.
    add_executable(rb_blitz_video_mode_intent_tests tests/video_mode_intent_tests.cpp)
    target_link_libraries(rb_blitz_video_mode_intent_tests PRIVATE rex::sdk)
    add_test(NAME video_mode_intent COMMAND rb_blitz_video_mode_intent_tests)

    add_executable(rb_blitz_native_pipeline_cache_tests tests/native_pipeline_cache_tests.cpp)
    target_include_directories(rb_blitz_native_pipeline_cache_tests PRIVATE
        "${REXSDK_DIR}/thirdparty/xxHash")
    target_link_libraries(rb_blitz_native_pipeline_cache_tests PRIVATE rex::base)
    if(WIN32)
        target_link_libraries(rb_blitz_native_pipeline_cache_tests PRIVATE ws2_32)
    endif()
    add_test(NAME native_pipeline_cache COMMAND rb_blitz_native_pipeline_cache_tests)

    add_executable(rb_blitz_visible_region_tests tests/visible_region_tests.cpp)
    target_include_directories(rb_blitz_visible_region_tests PRIVATE "${REXSDK_DIR}/include")
    add_test(NAME visible_region COMMAND rb_blitz_visible_region_tests)

    if(WIN32 AND REXGLUE_USE_VULKAN)
        add_executable(rb_blitz_vulkan_texture_descriptor_cache_tests
            tests/vulkan_texture_descriptor_cache_tests.cpp)
        target_include_directories(rb_blitz_vulkan_texture_descriptor_cache_tests PRIVATE
            "${REXSDK_DIR}/include")
        target_link_libraries(rb_blitz_vulkan_texture_descriptor_cache_tests PRIVATE Vulkan::Headers)
        add_test(NAME vulkan_texture_descriptor_cache COMMAND rb_blitz_vulkan_texture_descriptor_cache_tests)

        add_executable(rb_blitz_vulkan_texture_conversion_tests
            tests/vulkan_texture_conversion_tests.cpp
            "${REXSDK_DIR}/thirdparty/glslang/StandAlone/ResourceLimits.cpp")
        target_include_directories(rb_blitz_vulkan_texture_conversion_tests PRIVATE
            "${REXSDK_DIR}/include" "${REXSDK_DIR}/src" "${REXSDK_DIR}/thirdparty/glslang")
        target_link_libraries(rb_blitz_vulkan_texture_conversion_tests PRIVATE
            Vulkan::Headers glslang::SPIRV glslang)
        add_test(NAME vulkan_texture_conversion COMMAND rb_blitz_vulkan_texture_conversion_tests)
        set_tests_properties(vulkan_texture_conversion PROPERTIES SKIP_RETURN_CODE 77)
    endif()
    if(WIN32 AND TARGET rex::gpu-xenos-d3d12)
        add_executable(rb_blitz_xbox_guest_view_backing_tests tests/xbox_guest_view_backing_tests.cpp)
        target_include_directories(rb_blitz_xbox_guest_view_backing_tests PRIVATE "${REXSDK_DIR}/src")
        target_link_libraries(rb_blitz_xbox_guest_view_backing_tests PRIVATE rex::base)
        add_test(NAME xbox_guest_view_backing COMMAND rb_blitz_windows_test_runner
            $<TARGET_FILE:rb_blitz_xbox_guest_view_backing_tests>)
        add_executable(rb_blitz_d3d12_fence_sync_tests tests/d3d12_fence_sync_tests.cpp)
        target_include_directories(rb_blitz_d3d12_fence_sync_tests PRIVATE "${REXSDK_DIR}/include")
        target_link_libraries(rb_blitz_d3d12_fence_sync_tests PRIVATE d3d12 dxgi)
        add_test(NAME d3d12_fence_sync COMMAND rb_blitz_d3d12_fence_sync_tests)
        set_tests_properties(d3d12_fence_sync PROPERTIES SKIP_RETURN_CODE 77)
    endif()

    # Exercise the component conversion shared by the patched D3D12 and Vulkan texture caches.
    add_executable(rb_blitz_texture_conversion_tests tests/texture_conversion_tests.cpp)
    target_link_libraries(rb_blitz_texture_conversion_tests PRIVATE rex::base)
    if(WIN32)
        target_link_libraries(rb_blitz_texture_conversion_tests PRIVATE ws2_32)
    endif()
    add_test(NAME texture_conversion COMMAND rb_blitz_texture_conversion_tests)

    add_executable(rb_blitz_local_save_tests tests/local_save_tests.cpp src/util/sha256.cpp)
    target_include_directories(rb_blitz_local_save_tests PRIVATE src)
    add_test(NAME local_save COMMAND rb_blitz_local_save_tests)

    add_executable(rb_blitz_screenshots_tests tests/screenshots_tests.cpp src/fs/screenshots.cpp
        src/fs/screenshot_png.cpp)
    target_include_directories(rb_blitz_screenshots_tests PRIVATE src)
    target_link_libraries(rb_blitz_screenshots_tests PRIVATE SDL3::SDL3)
    add_test(NAME screenshots COMMAND rb_blitz_screenshots_tests)

    add_executable(rb_blitz_crypto_keytable_tests
        tests/crypto_keytable_tests.cpp
    )
    target_include_directories(rb_blitz_crypto_keytable_tests PRIVATE src)
    add_test(NAME crypto_keytable COMMAND rb_blitz_crypto_keytable_tests)

    if(WIN32 AND REXGLUE_ENTRYPOINT_GENERATED_SOURCES)
        # Execute the retail rank calculation and heading lookup, including the
        # tier-zero ASCII-pointer crash, with the production hook and isolated data.
        set(RBBLITZ_SONG_SORT_FIXTURE "${CMAKE_CURRENT_BINARY_DIR}/song_sort_guest.inc")
        add_custom_command(OUTPUT "${RBBLITZ_SONG_SORT_FIXTURE}"
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/song_sort_guest_fixture.py"
                    --generated "${CMAKE_SOURCE_DIR}/generated/default"
                    --output "${RBBLITZ_SONG_SORT_FIXTURE}"
            DEPENDS tests/song_sort_guest_fixture.py ${REXGLUE_ENTRYPOINT_GENERATED_SOURCES}
            VERBATIM)
        add_executable(rb_blitz_song_sort_tests tests/song_sort_tests.cpp
            src/hooks/song_sort.cpp "${RBBLITZ_SONG_SORT_FIXTURE}")
        target_include_directories(rb_blitz_song_sort_tests PRIVATE
            "${CMAKE_CURRENT_BINARY_DIR}" $<TARGET_PROPERTY:rb_blitz,INCLUDE_DIRECTORIES>)
        target_compile_definitions(rb_blitz_song_sort_tests PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
        target_link_libraries(rb_blitz_song_sort_tests PRIVATE rex::sdk)
        add_test(NAME song_sort COMMAND rb_blitz_song_sort_tests)

        set(RBBLITZ_MIDI_TRACKS_FIXTURE "${CMAKE_CURRENT_BINARY_DIR}/midi_tracks_guest.inc")
        add_custom_command(OUTPUT "${RBBLITZ_MIDI_TRACKS_FIXTURE}"
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/midi_tracks_guest_fixture.py"
                    --generated "${CMAKE_SOURCE_DIR}/generated/default"
                    --output "${RBBLITZ_MIDI_TRACKS_FIXTURE}"
            DEPENDS tests/midi_tracks_guest_fixture.py ${REXGLUE_ENTRYPOINT_GENERATED_SOURCES}
            VERBATIM)
        add_executable(rb_blitz_midi_tracks_tests tests/midi_tracks_tests.cpp
            src/hooks/midi_tracks.cpp "${RBBLITZ_MIDI_TRACKS_FIXTURE}")
        target_include_directories(rb_blitz_midi_tracks_tests PRIVATE
            "${CMAKE_CURRENT_BINARY_DIR}" $<TARGET_PROPERTY:rb_blitz,INCLUDE_DIRECTORIES>)
        target_compile_definitions(rb_blitz_midi_tracks_tests PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
        target_link_libraries(rb_blitz_midi_tracks_tests PRIVATE rex::sdk)
        add_test(NAME midi_tracks COMMAND rb_blitz_midi_tracks_tests)

        add_executable(rb_blitz_song_load_monitor_tests tests/song_load_monitor_tests.cpp
            src/platform/song_load_monitor.cpp src/platform/game_restart.cpp)
        target_include_directories(rb_blitz_song_load_monitor_tests PRIVATE src tests)
        add_dependencies(rb_blitz_song_load_monitor_tests rb_blitz_load_monitor)
        add_test(NAME song_load_monitor COMMAND rb_blitz_song_load_monitor_tests $<TARGET_FILE:rb_blitz_load_monitor>)
    endif()

    if(WIN32)
        add_executable(rb_blitz_crash_diagnostics_tests tests/crash_diagnostics_tests.cpp
            src/platform/crash_diagnostics.cpp)
        target_include_directories(rb_blitz_crash_diagnostics_tests PRIVATE src)
        target_link_libraries(rb_blitz_crash_diagnostics_tests PRIVATE dbghelp)
        add_test(NAME crash_diagnostics COMMAND rb_blitz_windows_test_runner
            $<TARGET_FILE:rb_blitz_crash_diagnostics_tests>)
    endif()

    add_executable(rb_blitz_payload_overlay_tests
        tests/payload_overlay_tests.cpp
    )
    target_include_directories(rb_blitz_payload_overlay_tests PRIVATE src)
    add_payload_test(payload_overlay rb_blitz_payload_overlay_tests)
    add_executable(rb_blitz_menu_archive_cache_tests
        tests/menu_archive_cache_tests.cpp src/fs/menu_archive_cache.cpp)
    target_include_directories(rb_blitz_menu_archive_cache_tests PRIVATE src)
    add_payload_test(menu_archive_cache rb_blitz_menu_archive_cache_tests)
    add_executable(rb_blitz_payload_overlay_runtime_tests
        tests/payload_overlay_runtime_tests.cpp src/fs/payload_overlay.cpp)
    target_include_directories(rb_blitz_payload_overlay_runtime_tests PRIVATE src tests)
    target_link_libraries(rb_blitz_payload_overlay_runtime_tests PRIVATE rex::sdk)
    add_payload_test(payload_overlay_runtime rb_blitz_payload_overlay_runtime_tests)

    # The HUD re-anchor rule (src/hooks/hud_layout.h). Header-only: the policy is arithmetic
    # and has no boot frame, no guest and no SDK in it, which is the point of the seam.
    add_executable(rb_blitz_hud_layout_tests
        tests/hud_layout_tests.cpp
    )
    target_include_directories(rb_blitz_hud_layout_tests PRIVATE src)
    add_test(NAME hud_layout COMMAND rb_blitz_hud_layout_tests)

    if(WIN32 OR APPLE)
        add_executable(rb_blitz_native_list_draw_tests
            tests/native_list_draw_tests.cpp src/input/native_list_draw.cpp)
        target_include_directories(rb_blitz_native_list_draw_tests PRIVATE src tests)
        target_link_libraries(rb_blitz_native_list_draw_tests PRIVATE rex::sdk)
        add_payload_test(native_list_draw rb_blitz_native_list_draw_tests)
        add_executable(rb_blitz_native_mesh_runtime_tests
            tests/native_mesh_runtime_tests.cpp src/input/native_mesh.cpp
            src/input/touch_gestures.cpp)
        target_include_directories(rb_blitz_native_mesh_runtime_tests PRIVATE src tests)
        target_link_libraries(rb_blitz_native_mesh_runtime_tests PRIVATE rex::sdk)
        add_test(NAME native_mesh_runtime COMMAND rb_blitz_native_mesh_runtime_tests)
        # Exercise the production WorldXfm hook with isolated live-object fixtures.
        add_executable(rb_blitz_hud_layout_runtime_tests
            tests/hud_layout_runtime_tests.cpp src/hooks/hud_layout_runtime.cpp
            src/settings/runtime_settings.cpp)
        target_include_directories(rb_blitz_hud_layout_runtime_tests PRIVATE src)
        target_link_libraries(rb_blitz_hud_layout_runtime_tests PRIVATE rex::sdk)
        add_test(NAME hud_layout_runtime COMMAND rb_blitz_hud_layout_runtime_tests)
        add_executable(rb_blitz_portrait_layout_tests
            tests/portrait_layout_tests.cpp src/hooks/portrait_layout.cpp
            src/settings/window_policy.cpp)
        target_include_directories(rb_blitz_portrait_layout_tests PRIVATE src tests)
        target_link_libraries(rb_blitz_portrait_layout_tests PRIVATE rex::sdk)
        add_payload_test(portrait_layout rb_blitz_portrait_layout_tests)
        add_executable(rb_blitz_portrait_dialog_tests tests/portrait_dialog_tests.cpp
            src/ui/portrait_dialog.cpp)
        target_include_directories(rb_blitz_portrait_dialog_tests PRIVATE src tests)
        target_link_libraries(rb_blitz_portrait_dialog_tests PRIVATE rex::sdk)
        add_payload_test(portrait_dialog rb_blitz_portrait_dialog_tests)
        add_executable(rb_blitz_portrait_camera_tests tests/portrait_camera_tests.cpp src/hooks/portrait_camera.cpp)
        target_include_directories(rb_blitz_portrait_camera_tests PRIVATE src tests)
        target_link_libraries(rb_blitz_portrait_camera_tests PRIVATE rex::sdk)
        add_payload_test(portrait_camera rb_blitz_portrait_camera_tests)
        # The same isolated fixtures also exercise the iOS-only placement and
        # input-source gate on a native host, without navigating the game.
        add_executable(rb_blitz_touch_hud_runtime_tests
            tests/hud_layout_runtime_tests.cpp src/hooks/hud_layout_runtime.cpp
            src/settings/runtime_settings.cpp)
        target_compile_definitions(rb_blitz_touch_hud_runtime_tests PRIVATE RB_BLITZ_IOS=1)
        target_include_directories(rb_blitz_touch_hud_runtime_tests PRIVATE src tests)
        target_link_libraries(rb_blitz_touch_hud_runtime_tests PRIVATE rex::sdk)
        add_test(NAME touch_hud_runtime COMMAND rb_blitz_touch_hud_runtime_tests)
    endif()

    # The window's own size (src/settings/window_policy.h, P2): how a fixed-size window is fitted
    # into the display's usable area without changing its aspect, and the physical -> logical
    # conversion `window_width`/`window_height` are expressed in. SDK-free arithmetic like the HUD
    # rule above, and tested for the same reason - the rule is the requirement.
    add_executable(rb_blitz_window_policy_tests
        tests/window_policy_tests.cpp
        src/settings/window_policy.cpp
    )
    target_include_directories(rb_blitz_window_policy_tests PRIVATE src)
    add_test(NAME window_policy COMMAND rb_blitz_window_policy_tests)

    add_executable(rb_blitz_display_mode_tests
        tests/display_mode_tests.cpp
        src/settings/display_runtime.cpp
        src/settings/runtime_settings.cpp
        src/settings/runtime_values.cpp
        src/settings/graphics_settings.cpp
        src/settings/store.cpp
        src/settings/schema.cpp
        src/settings/model.cpp
        src/profile/profile.cpp
        src/profile/profile_path.cpp
    )
    target_include_directories(rb_blitz_display_mode_tests PRIVATE src)
    target_link_libraries(rb_blitz_display_mode_tests PRIVATE rex::sdk SDL3::SDL3)
    add_test(NAME display_mode COMMAND rb_blitz_display_mode_tests)

    add_executable(rb_blitz_path_policy_tests
        tests/path_policy_tests.cpp
    )
    target_include_directories(rb_blitz_path_policy_tests PRIVATE src)
    add_test(NAME path_policy COMMAND rb_blitz_path_policy_tests)

    add_executable(rb_blitz_fingerprint_tests
        tests/fingerprint_tests.cpp
        src/util/sha256.cpp
        src/util/game_fingerprint.cpp
    )
    target_include_directories(rb_blitz_fingerprint_tests PRIVATE src)

    set(RBBLITZ_FINGERPRINT_TEST_ARGS --project-dir "${CMAKE_CURRENT_SOURCE_DIR}")
    if(RBBLITZ_ALLOW_MODIFIED_GAME_DATA)
        list(APPEND RBBLITZ_FINGERPRINT_TEST_ARGS --allow-mismatch)
    endif()
    add_test(NAME fingerprint
             COMMAND rb_blitz_fingerprint_tests ${RBBLITZ_FINGERPRINT_TEST_ARGS})

    add_executable(rb_blitz_native_mouse_tests
        tests/native_mouse_tests.cpp
    )
    find_package(Threads REQUIRED)
    target_include_directories(rb_blitz_native_mouse_tests PRIVATE src)
    target_link_libraries(rb_blitz_native_mouse_tests PRIVATE Threads::Threads)
    add_test(NAME native_mouse COMMAND rb_blitz_native_mouse_tests)
    add_executable(rb_blitz_present_resize_tests tests/present_resize_tests.cpp)
    target_include_directories(rb_blitz_present_resize_tests PRIVATE tests "${REXSDK_DIR}/src")
    add_test(NAME present_resize COMMAND rb_blitz_present_resize_tests)

    add_executable(rb_blitz_probe_trace_tests
        tests/probe_trace_tests.cpp
        src/diag/probe_trace.cpp
    )
    target_include_directories(rb_blitz_probe_trace_tests PRIVATE src)
    add_test(NAME probe_trace COMMAND rb_blitz_probe_trace_tests)

    add_executable(rb_blitz_dlc_layout_tests
        tests/dlc_layout_tests.cpp
    )
    target_include_directories(rb_blitz_dlc_layout_tests PRIVATE src)
    add_test(NAME dlc_layout COMMAND rb_blitz_dlc_layout_tests)

    # The flat DLC library (src/fs/dlc_library.h): what a package says it is, what a
    # recursive walk of a dumped song folder finds, and the names the guest can carry
    # back. SDK-free like the layout tests above, and for the same reason.
    add_executable(rb_blitz_dlc_library_tests
        tests/dlc_library_tests.cpp
    )
    target_include_directories(rb_blitz_dlc_library_tests PRIVATE src)
    add_test(NAME dlc_library COMMAND rb_blitz_dlc_library_tests)

    foreach(component audio chart archive pkg)
        set(target rb_blitz_native_song_${component}_tests)
        add_executable(${target}
            tests/native_song_${component}_tests.cpp
            src/fs/native_song_${component}.cpp
        )
        target_include_directories(${target} PRIVATE src tests)
        if(component STREQUAL "audio")
            target_sources(${target} PRIVATE src/fs/native_song_audio_decode.cpp)
            target_link_libraries(${target} PRIVATE rb_blitz_native_song_codecs)
        elseif(component STREQUAL "pkg")
            target_link_libraries(${target} PRIVATE ${RBBLITZ_SONG_CRYPTO})
        endif()
        add_test(NAME native_song_${component} COMMAND ${target})
    endforeach()

    add_executable(rb_blitz_native_song_ps3_assets_tests
        tests/native_song_ps3_assets_tests.cpp
        src/fs/native_song_edat.cpp
        src/fs/native_song_ps3_mogg.cpp
        src/fs/native_song_audio.cpp
    )
    target_include_directories(rb_blitz_native_song_ps3_assets_tests PRIVATE src tests)
    target_link_libraries(rb_blitz_native_song_ps3_assets_tests PRIVATE ${RBBLITZ_SONG_CRYPTO})
    add_test(NAME native_song_ps3_assets COMMAND rb_blitz_native_song_ps3_assets_tests)

    add_executable(rb_blitz_native_song_rb4_tests
        tests/native_song_rb4_tests.cpp
        src/fs/native_song_rb4.cpp src/fs/native_song_folders.cpp
        src/fs/native_song_ps3.cpp src/fs/native_song_ps3_mogg.cpp src/fs/native_song_edat.cpp
        src/fs/native_song_audio.cpp src/fs/native_song_audio_decode.cpp
        src/fs/native_song_chart.cpp src/fs/native_song_archive.cpp src/fs/native_song_pkg.cpp
        src/assets/texture_codec.cpp src/hooks/menu_music_metadata.cpp
        src/ui/dtb_author.cpp src/ui/menu_options.cpp src/util/sha256.cpp)
    target_include_directories(rb_blitz_native_song_rb4_tests PRIVATE src tests)
    target_link_libraries(rb_blitz_native_song_rb4_tests PRIVATE
        ${RBBLITZ_SONG_CRYPTO} rb_blitz_native_song_codecs)
    if(WIN32)
        target_sources(rb_blitz_native_song_rb4_tests PRIVATE src/platform/image_decode_wic.cpp)
        target_link_libraries(rb_blitz_native_song_rb4_tests PRIVATE windowscodecs ole32)
    else()
        target_sources(rb_blitz_native_song_rb4_tests PRIVATE src/platform/image_decode_stb.cpp)
        target_include_directories(rb_blitz_native_song_rb4_tests PRIVATE
            "${REXSDK_DIR}/thirdparty/stb")
    endif()
    add_test(NAME native_song_rb4 COMMAND rb_blitz_native_song_rb4_tests)

    add_executable(rb_blitz_content_progress_tests tests/content_progress_tests.cpp)
    target_include_directories(rb_blitz_content_progress_tests PRIVATE src)
    add_test(NAME content_progress COMMAND rb_blitz_content_progress_tests)

    # The in-game refresh's two rules (src/fs/refresh_state.h): one refresh at a time, and
    # a finished one published exactly once. SDK-free and thread-free like the DLC tests
    # above; the caller owns the threads, so the state machine is what is testable.
    add_executable(rb_blitz_refresh_state_tests
        tests/refresh_state_tests.cpp
    )
    target_include_directories(rb_blitz_refresh_state_tests PRIVATE src)
    add_test(NAME refresh_state COMMAND rb_blitz_refresh_state_tests)

    if(WIN32)
        # Exercise the actual connect-panel hooks with fake guest memory and native
        # continuations, without launching or navigating the game.
        add_executable(rb_blitz_refresh_discovery_tests
            tests/refresh_discovery_tests.cpp src/hooks/dlc_refresh.cpp)
        target_include_directories(rb_blitz_refresh_discovery_tests PRIVATE src)
        target_link_libraries(rb_blitz_refresh_discovery_tests PRIVATE rex::sdk)
        add_test(NAME refresh_discovery COMMAND rb_blitz_refresh_discovery_tests)
    endif()

    # The typed guest<->host settings channel (src/hooks/settings_bridge.h, P1): exact namespace
    # matching, bounded and checksummed frames, structured status and idempotent request ids.
    # SDK-free like the tests above; the guest hook that carries the frames needs the SDK and a
    # boot, and is deliberately not here.
    add_executable(rb_blitz_settings_bridge_tests
        tests/settings_bridge_tests.cpp
        src/hooks/settings_bridge.cpp
    )
    target_include_directories(rb_blitz_settings_bridge_tests PRIVATE src)
    add_test(NAME settings_bridge COMMAND rb_blitz_settings_bridge_tests)

    # The authoring side of the compiled-DTA grammar (src/ui/dtb_author.h, P1): produce a
    # definition of our own rather than edit one the title already has. SDK-free, and it reuses
    # menu_options::EncodeFile, so the test links that module too. The real-file case is opt-in:
    # pass a .dtb path as argv[1] to check the grammar against actual content; the CMake test
    # runs without one, so no retail asset is ever needed.
    add_executable(rb_blitz_dtb_author_tests
        tests/dtb_author_tests.cpp
        src/ui/dtb_author.cpp
        src/ui/menu_options.cpp
    )
    target_include_directories(rb_blitz_dtb_author_tests PRIVATE src)
    add_test(NAME dtb_author COMMAND rb_blitz_dtb_author_tests)

    # P1's native screen (src/ui/settings_screen.h): the authored Advanced Settings definition, the
    # two edits that make the retail main menu reach it, and the request paths it writes - checked
    # against the bridge's own text grammar, which is what a DTA script spells as a literal.
    # SDK-free; the fixtures are synthetic retail shapes, so no retail content is needed.
    add_executable(rb_blitz_settings_screen_tests
        tests/settings_screen_tests.cpp
        src/ui/settings_screen.cpp
        src/ui/input_font_scene.cpp
        src/ui/dtb_author.cpp
        src/ui/menu_options.cpp
        src/hooks/settings_bridge.cpp
        # The suite pins the store's master switch to the schema's own
        # compiled default, so the schema table is linked rather than re-spelled here.
        src/settings/model.cpp
        src/settings/schema.cpp
        src/settings/ultimate_adapter.cpp
        # P7: the surface now emits the Controls rows, whose token grammar and labels live in the
        # profile's own vocabulary.
        src/profile/input_rows.cpp
        src/profile/remap.cpp
        src/profile/gameplay_remap.cpp
        # The help captions' retail-page resolver: its table is half of the surface's caption
        # coverage (the other half lives in settings_screen.cpp), so it is tested beside it.
        src/ui/help_topics.cpp
    )
    target_include_directories(rb_blitz_settings_screen_tests PRIVATE src)
    add_test(NAME settings_screen COMMAND rb_blitz_settings_screen_tests)

    # The archive half of the generated Help & Options payload (src/settings/menu_payload.cpp):
    # that extending the mounted patch archive keeps it a *one-part* archive, because the title has
    # never read a two-part one and a boot that offered it one hung inside our own read hook
    # (docs/settings/status.md (part 2, the black startup)). The assertions run through
    # src/settings/ultimate_adapter.cpp's own v6 reader, so the fixture and the product cannot drift
    # apart. SDK-free: the fixtures are an index and bytes, no retail content.
    add_executable(rb_blitz_menu_payload_tests
        tests/menu_payload_tests.cpp
        src/settings/menu_payload.cpp
        src/ui/song_management_payload.cpp
        src/settings/ultimate_adapter.cpp
        src/ui/settings_screen.cpp
        src/ui/input_font_scene.cpp
        src/ui/dtb_author.cpp
        src/ui/menu_options.cpp
        src/profile/input_rows.cpp
        src/profile/remap.cpp
        src/profile/gameplay_remap.cpp
        # The retail store screen's payload edits (`FindNetcacheInit`, `PointNetcacheAtLocalServer`,
        # `PointUiNetcacheAtLocalServer`, `AddStoreEntryBypass`) live here; without it the target
        # links only while nothing in menu_payload.cpp reaches that section.
        src/store/store_payload.cpp
    )
    target_include_directories(rb_blitz_menu_payload_tests PRIVATE src)
    add_payload_test(menu_payload rb_blitz_menu_payload_tests)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/game/gen/main_xbox.hdr")
        add_payload_test(calibration_records rb_blitz_menu_payload_tests
            check-calibration-archive "${CMAKE_CURRENT_SOURCE_DIR}/game")
        add_payload_test(offline_powerup_records rb_blitz_menu_payload_tests
            check-offline-powerups "${CMAKE_CURRENT_SOURCE_DIR}/game")
        add_payload_test(song_management_records rb_blitz_menu_payload_tests
            check-song-management "${CMAKE_CURRENT_SOURCE_DIR}/game")
    endif()
    add_executable(rb_blitz_offline_powerups_tests
        tests/offline_powerups_tests.cpp src/hooks/offline_powerups.cpp)
    target_include_directories(rb_blitz_offline_powerups_tests PRIVATE src)
    target_link_libraries(rb_blitz_offline_powerups_tests PRIVATE rex::sdk)
    rexglue_configure_target(rb_blitz_offline_powerups_tests)
    add_payload_test(offline_powerups rb_blitz_offline_powerups_tests)

    # R9's pool and deck (src/hooks/menu_music_pool.h): that a merged pack's songs are all
    # pooled and sampled at random, and that no song is ever dealt twice in a row. The hook
    # that uses it (src/hooks/shell_music.cpp) needs the SDK and a boot; this half does not.
    add_executable(rb_blitz_menu_music_pool_tests
        tests/menu_music_pool_tests.cpp
        src/hooks/menu_music_metadata.cpp
        src/ui/dtb_author.cpp
        src/ui/menu_options.cpp
    )
    target_include_directories(rb_blitz_menu_music_pool_tests PRIVATE src)
    add_test(NAME menu_music_pool COMMAND rb_blitz_menu_music_pool_tests)

    add_executable(rb_blitz_menu_music_nav_tests
        tests/menu_music_nav_tests.cpp
        src/profile/remap.cpp
        src/input/menu_music_nav.cpp
        src/hooks/menu_music_now_playing.cpp
    )
    target_include_directories(rb_blitz_menu_music_nav_tests PRIVATE src)
    add_test(NAME menu_music_nav COMMAND rb_blitz_menu_music_nav_tests)

    add_executable(rb_blitz_menu_music_queue_tests tests/menu_music_queue_tests.cpp)
    target_include_directories(rb_blitz_menu_music_queue_tests PRIVATE src)
    add_test(NAME menu_music_queue COMMAND rb_blitz_menu_music_queue_tests)
    set_tests_properties(menu_music_queue PROPERTIES TIMEOUT 20)

    add_executable(rb_blitz_menu_music_session_tests tests/menu_music_session_tests.cpp)
    target_include_directories(rb_blitz_menu_music_session_tests PRIVATE src)
    add_test(NAME menu_music_session COMMAND rb_blitz_menu_music_session_tests)
    add_executable(rb_blitz_menu_music_catalog_tests tests/menu_music_catalog_tests.cpp)
    target_include_directories(rb_blitz_menu_music_catalog_tests PRIVATE src)
    add_test(NAME menu_music_catalog COMMAND rb_blitz_menu_music_catalog_tests)

    add_executable(rb_blitz_menu_music_cache_tests tests/menu_music_cache_tests.cpp)
    target_include_directories(rb_blitz_menu_music_cache_tests PRIVATE src)
    target_link_libraries(rb_blitz_menu_music_cache_tests PRIVATE rex::sdk)
    rexglue_configure_target(rb_blitz_menu_music_cache_tests)
    add_test(NAME menu_music_cache COMMAND rb_blitz_menu_music_cache_tests)

    add_executable(rb_blitz_song_content_safety_tests tests/song_content_safety_tests.cpp
        src/fs/dlc_song_metadata.cpp src/hooks/menu_music_metadata.cpp
        src/ui/dtb_author.cpp src/ui/menu_options.cpp
        src/library/song_management.cpp src/library/song_management_runtime.cpp
        src/store/store_library_index.cpp src/store/rhythmverse_client.cpp src/util/sha256.cpp)
    target_include_directories(rb_blitz_song_content_safety_tests PRIVATE src
        "${REXSDK_DIR}/thirdparty/inja/third_party/include")
    target_link_libraries(rb_blitz_song_content_safety_tests PRIVATE rex::sdk rb_blitz_song_versions)
    rexglue_configure_target(rb_blitz_song_content_safety_tests)
    add_test(NAME song_content_safety COMMAND rb_blitz_song_content_safety_tests)

    add_executable(rb_blitz_menu_music_guest_tests tests/menu_music_guest_tests.cpp)
    target_include_directories(rb_blitz_menu_music_guest_tests PRIVATE src)
    target_link_libraries(rb_blitz_menu_music_guest_tests PRIVATE rex::sdk)
    add_test(NAME menu_music_guest COMMAND rb_blitz_menu_music_guest_tests)

    add_executable(rb_blitz_menu_music_runtime_tests tests/menu_music_runtime_tests.cpp
        src/settings/ultimate_adapter.cpp src/settings/runtime_settings.cpp
        src/input/menu_music_nav.cpp src/hooks/menu_music_now_playing.cpp
        src/library/song_management.cpp src/library/song_management_runtime.cpp src/store/store_library_index.cpp
        src/store/rhythmverse_client.cpp src/util/sha256.cpp
        src/ui/menu_music_artwork.cpp src/assets/texture_codec.cpp
        src/hooks/menu_music_metadata.cpp src/ui/dtb_author.cpp src/ui/menu_options.cpp)
    target_include_directories(rb_blitz_menu_music_runtime_tests PRIVATE src
        "${REXSDK_DIR}/thirdparty/inja/third_party/include")
    target_link_libraries(rb_blitz_menu_music_runtime_tests PRIVATE rex::sdk rb_blitz_song_versions)
    rexglue_configure_target(rb_blitz_menu_music_runtime_tests)
    add_test(NAME menu_music_runtime COMMAND rb_blitz_menu_music_runtime_tests)
    add_executable(rb_blitz_startup_splasher_tests tests/startup_splasher_tests.cpp)
    target_include_directories(rb_blitz_startup_splasher_tests PRIVATE src)
    target_link_libraries(rb_blitz_startup_splasher_tests PRIVATE rex::sdk)
    add_test(NAME startup_splasher COMMAND rb_blitz_startup_splasher_tests)
    add_test(NAME menu_music_startup_blocked COMMAND rb_blitz_menu_music_runtime_tests --startup-blocked)
    add_test(NAME menu_music_startup_no_base COMMAND rb_blitz_menu_music_runtime_tests --startup-no-base)
    add_test(NAME menu_music_cold_catalog COMMAND rb_blitz_menu_music_runtime_tests --cold-catalog)
    add_test(NAME menu_music_cold_refill COMMAND rb_blitz_menu_music_runtime_tests --cold-refill)
    add_test(NAME menu_music_cold_hidden_songs COMMAND rb_blitz_menu_music_runtime_tests --cold-hidden-songs)
    set_tests_properties(menu_music_cold_refill menu_music_cold_hidden_songs PROPERTIES TIMEOUT 30)
    set_tests_properties(menu_music_startup_blocked menu_music_startup_no_base PROPERTIES TIMEOUT 15)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/game/gen/main_xbox.hdr")
        add_test(NAME menu_music_runtime_base_game COMMAND rb_blitz_menu_music_runtime_tests
                 "${CMAKE_CURRENT_SOURCE_DIR}/game")
    endif()

    add_executable(rb_blitz_menu_music_player_tests tests/menu_music_player_tests.cpp
        src/ui/menu_music_artwork.cpp src/assets/texture_codec.cpp)
    target_include_directories(rb_blitz_menu_music_player_tests PRIVATE src)
    add_test(NAME menu_music_player COMMAND rb_blitz_menu_music_player_tests)
    set_tests_properties(menu_music_player PROPERTIES TIMEOUT 20)

    add_executable(rb_blitz_menu_music_artwork_probe tools/menu_music_artwork_probe.cpp
        src/ui/menu_music_artwork.cpp src/assets/texture_codec.cpp
        src/fs/dlc_song_metadata.cpp src/hooks/menu_music_metadata.cpp src/ui/dtb_author.cpp src/ui/menu_options.cpp)
    target_include_directories(rb_blitz_menu_music_artwork_probe PRIVATE src)
    target_link_libraries(rb_blitz_menu_music_artwork_probe PRIVATE rex::sdk)
    rexglue_configure_target(rb_blitz_menu_music_artwork_probe)

    # The menu filter's edit (src/ui/menu_options.cpp): the compiled DTA grammar, the
    # byte-neutral rewrite and the title's SHA-1, run against a synthetic fixture built
    # in the test itself - no boot, and no retail content (D14).
    add_executable(rb_blitz_menu_options_tests
        tests/menu_options_tests.cpp
        src/ui/menu_options.cpp
    )
    target_include_directories(rb_blitz_menu_options_tests PRIVATE src)
    add_test(NAME menu_options COMMAND rb_blitz_menu_options_tests)

    add_executable(rb_blitz_ultimate_plan_tests
        tests/ultimate_plan_tests.cpp
    )
    target_include_directories(rb_blitz_ultimate_plan_tests PRIVATE src)
    add_test(NAME ultimate_plan COMMAND rb_blitz_ultimate_plan_tests)

    add_executable(rb_blitz_toolchain_tests
        tests/toolchain_tests.cpp
        src/util/toolchain_pin.cpp
    )
    target_include_directories(rb_blitz_toolchain_tests PRIVATE src)
    add_test(NAME toolchain
             COMMAND rb_blitz_toolchain_tests --project-dir "${CMAKE_CURRENT_SOURCE_DIR}")

    # The controller profile: path resolution and the reader/writer the game's own input
    # configuration uses (docs/settings/contracts.md section 2). SDK-free, so it runs without booting
    # anything. The suite was P0.3's `controller_settings_profile` until the external settings
    # executable was retired; the contract checks are unchanged.
    add_executable(rb_blitz_profile_tests
        tests/profile_tests.cpp
        src/profile/profile.cpp
        src/profile/profile_path.cpp
    )
    target_include_directories(rb_blitz_profile_tests PRIVATE src)
    add_test(NAME profile COMMAND rb_blitz_profile_tests)

    # D16's vocabulary: the `[remap]` grammar, what the profile round-trips, and the rewrite
    # itself. Dependency-free like the profile tests - no pad, no window, no SDL - because the
    # device side is only the callback the game hands the rewrite (src/input/remap.cpp). Renamed
    # from `controller_settings_remap` when the external executable retired; same checks.
    add_executable(rb_blitz_profile_remap_tests
        tests/profile_remap_tests.cpp
        src/profile/profile.cpp
        src/profile/remap.cpp
    )
    target_include_directories(rb_blitz_profile_remap_tests PRIVATE src)
    add_test(NAME profile_remap COMMAND rb_blitz_profile_remap_tests)

    # P1 of the gameplay-mapping plan: the two gameplay tables, their per-table source kinds,
    # their compiled defaults and the profile storage all three tables share. Dependency-free like
    # the remap suite: no pad, no window, no SDL, no boot.
    add_executable(rb_blitz_gameplay_remap_tests
        tests/gameplay_remap_tests.cpp
        src/profile/profile.cpp
        src/profile/gameplay_remap.cpp
        src/profile/remap.cpp
    )
    target_include_directories(rb_blitz_gameplay_remap_tests PRIVATE src)
    add_test(NAME gameplay_remap COMMAND rb_blitz_gameplay_remap_tests)

    # P2 of the gameplay-mapping plan: the source gates, the physical snapshot's source-kind
    # classification, the per-table exclusion of the other kind, the action edges and the
    # boundary rule. SDK-free and SDL-free - the device layer is the plain data a sampler hands
    # in - so the rules are pinned without a pad, a window or a boot.
    add_executable(rb_blitz_input_gates_tests
        tests/input_gates_tests.cpp
        src/input/source_gates.cpp
        src/profile/profile.cpp
        src/profile/gameplay_remap.cpp
        src/profile/remap.cpp
    )
    target_include_directories(rb_blitz_input_gates_tests PRIVATE src)
    add_test(NAME input_gates COMMAND rb_blitz_input_gates_tests)

    add_executable(rb_blitz_last_device_tests
        tests/last_device_tests.cpp
        src/input/last_device.cpp
    )
    target_include_directories(rb_blitz_last_device_tests PRIVATE src)
    add_test(NAME last_device COMMAND rb_blitz_last_device_tests)

    add_executable(rb_blitz_loading_text_tests tests/loading_text_tests.cpp)
    target_include_directories(rb_blitz_loading_text_tests PRIVATE src)
    add_payload_test(loading_text rb_blitz_loading_text_tests)

    # P7 of the gameplay-mapping plan: the in-game Controls rows. The `input.*` grammar, the
    # listening session's release-first and wrong-kind rules, and the store's one-writer save
    # against a temporary profile. SDK-free and SDL-free, like the store itself.
    add_executable(rb_blitz_input_bindings_tests
        tests/input_bindings_tests.cpp
        src/input/input_capture.cpp
        src/input/input_store.cpp
        src/input/effective_input.cpp
        src/input/input_icons.cpp
        src/controller_schemes/schemes.cpp
        src/assets/texture_codec.cpp
        src/ui/input_icon_rows.cpp
        src/input/last_device.cpp
        src/profile/input_rows.cpp
        src/profile/profile.cpp
        src/profile/profile_path.cpp
        src/profile/gameplay_remap.cpp
        src/profile/remap.cpp
    )
    if(WIN32)
        target_sources(rb_blitz_input_bindings_tests PRIVATE src/controller_schemes/png_wic.cpp)
        target_link_libraries(rb_blitz_input_bindings_tests PRIVATE windowscodecs ole32)
    endif()
    target_include_directories(rb_blitz_input_bindings_tests PRIVATE src)
    add_test(NAME input_bindings COMMAND rb_blitz_input_bindings_tests)

    # The SDK-free settings store (docs/settings/contracts.md section 5) includes the
    # comment-preserving TOML editor, the typed document, atomic replace, and the conflict
    # rule that never lets a second writer clobber a hand edit. No SDK, no boot.
    add_executable(rb_blitz_settings_store_tests
        tests/settings_store_tests.cpp
        src/settings/model.cpp
        src/settings/schema.cpp
        src/settings/store.cpp
    )
    target_include_directories(rb_blitz_settings_store_tests PRIVATE src)
    add_test(NAME settings_store COMMAND rb_blitz_settings_store_tests)

    # P3: the path file and the legacy migration. Compiled from src/ because the game reads
    # the same files, and from src/profile because the migration consumes the profile model.
    add_executable(rb_blitz_settings_migration_tests
        tests/settings_migration_tests.cpp
        src/settings/model.cpp
        src/settings/schema.cpp
        src/settings/store.cpp
        src/settings/paths.cpp
        src/settings/migration.cpp
        src/profile/profile.cpp
        src/profile/profile_path.cpp
    )
    target_include_directories(rb_blitz_settings_migration_tests PRIVATE src)
    add_test(NAME settings_migration COMMAND rb_blitz_settings_migration_tests)

    # P3: the settings service. Requested/effective/pending, revisioned transactions, the
    # durable commit, the provider save seam and the restart handshake. No SDK, no boot.
    add_executable(rb_blitz_settings_service_tests
        tests/settings_service_tests.cpp
        src/settings/hot_apply.cpp
        src/settings/model.cpp
        src/settings/schema.cpp
        src/settings/store.cpp
        src/settings/paths.cpp
        src/settings/migration.cpp
        src/settings/cvars.cpp
        src/settings/service.cpp
        src/settings/ultimate_adapter.cpp
        src/ui/dtb_author.cpp
        src/ui/menu_options.cpp
        src/profile/profile.cpp
        src/profile/profile_path.cpp
    )
    target_include_directories(rb_blitz_settings_service_tests PRIVATE src)
    add_test(NAME settings_service COMMAND rb_blitz_settings_service_tests)
    add_executable(rb_blitz_mobile_render_scale_policy_tests tests/mobile_render_scale_policy_tests.cpp)
    target_include_directories(rb_blitz_mobile_render_scale_policy_tests PRIVATE src tests)
    add_test(NAME mobile_render_scale_policy COMMAND rb_blitz_mobile_render_scale_policy_tests)
    add_executable(rb_blitz_ios_resize_settling_tests tests/ios_resize_settling_tests.cpp)
    target_include_directories(rb_blitz_ios_resize_settling_tests PRIVATE src)
    add_test(NAME ios_resize_settling COMMAND rb_blitz_ios_resize_settling_tests)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/game/ultimate/gen/patch_xbox.hdr")
        add_test(NAME settings_restore_payload
                 COMMAND rb_blitz_settings_service_tests
                         "${CMAKE_CURRENT_SOURCE_DIR}/game/ultimate")
    endif()

    # P4: graphics capabilities and the graphics policy. The same SDK-free settings modules the
    # service test links (the policy implements the service's Reconciler interface), plus the
    # two P4 files. No SDK, no boot, no GPU: the probe results are plain data.
    add_executable(rb_blitz_settings_graphics_tests
        tests/settings_graphics_tests.cpp
        src/settings/graphics_boot.cpp
        src/settings/model.cpp
        src/settings/schema.cpp
        src/settings/store.cpp
        src/settings/paths.cpp
        src/settings/migration.cpp
        src/settings/cvars.cpp
        src/settings/service.cpp
        src/settings/capabilities.cpp
        src/settings/graphics_policy.cpp
        src/profile/profile.cpp
        src/profile/profile_path.cpp
    )
    target_include_directories(rb_blitz_settings_graphics_tests PRIVATE src)
    add_test(NAME settings_graphics COMMAND rb_blitz_settings_graphics_tests)

    # P6: the Ultimate provider adapter (src/settings/ultimate_adapter.h). SDK-free: the ark
    # index reader, the compiled-DTA shape check over the provider's own definitions, the frozen
    # row bindings and the provider's settings-file reader/writer. Links the DTB parser for the
    # shape check. Its real-installation leg is opt-in - pass the payload root as argv[1] -
    # because the payload is local, gitignored content; the hermetic leg authors a fixture with
    # the same builder.
    add_executable(rb_blitz_ultimate_adapter_tests
        tests/ultimate_adapter_tests.cpp
        src/settings/ultimate_adapter.cpp
        src/ui/dtb_author.cpp
        src/ui/menu_options.cpp
    )
    target_include_directories(rb_blitz_ultimate_adapter_tests PRIVATE src)
    add_test(NAME ultimate_adapter COMMAND rb_blitz_ultimate_adapter_tests)
    # P0: read-only, bounded audit of the owner's installed provider DTBs. Run manually;
    # it emits only known variable reference counts and original callback names as JSON.
    add_executable(rb_blitz_settings_provider_audit
        tools/settings_provider_audit.cpp
        src/settings/ultimate_adapter.cpp
        src/ui/dtb_author.cpp
        src/ui/menu_options.cpp
    )
    target_include_directories(rb_blitz_settings_provider_audit PRIVATE src)
    # The same binary, run against the installed payload, is the fidelity check for the fixture.
    # Registered only when that payload is actually in the checkout: `game/` is local, gitignored
    # content, so an unconfigured clone must not gain a test that cannot pass.
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/game/ultimate/gen/patch_xbox.hdr")
        add_test(NAME ultimate_adapter_payload
                 COMMAND rb_blitz_ultimate_adapter_tests
                         "${CMAKE_CURRENT_SOURCE_DIR}/game/ultimate")
        add_test(NAME settings_provider_audit_payload
                 COMMAND rb_blitz_settings_provider_audit
                         "${CMAKE_CURRENT_SOURCE_DIR}/game/ultimate" --check)
    endif()

    # P9's application-strategy seam (src/settings/hot_apply.h). SDK-free: it links the schema
    # (the apply-policy table), model, strategy and provider adapter so the
    # test can assert the schema's strategy table and the provider's own row table agree instead of
    # drifting apart.
    add_executable(rb_blitz_settings_hot_apply_tests
        tests/settings_hot_apply_tests.cpp
        src/settings/model.cpp
        src/settings/schema.cpp
        src/settings/hot_apply.cpp
        src/settings/ultimate_adapter.cpp
        src/ui/dtb_author.cpp
        src/ui/menu_options.cpp
    )
    target_include_directories(rb_blitz_settings_hot_apply_tests PRIVATE src)
    add_test(NAME settings_hot_apply COMMAND rb_blitz_settings_hot_apply_tests)

    # P9's restart coordinator (src/platform/game_restart.h). SDK-free and dependency-free: the
    # token, the argument rebuild and the state machine are pure, and the process half runs for
    # real - the test spawns *itself* as the child, so the wait-for-the-parent's-verified-identity
    # behaviour is measured against live processes rather than mocked.
    add_executable(rb_blitz_game_restart_tests
        tests/game_restart_tests.cpp
        src/platform/game_restart.cpp
        src/platform/window_host.cpp
    )
    target_include_directories(rb_blitz_game_restart_tests PRIVATE src)
    if(WIN32)
        target_link_libraries(rb_blitz_game_restart_tests PRIVATE user32 gdi32)
    endif()
    add_test(NAME game_restart COMMAND rb_blitz_game_restart_tests)

    # P11a: the guest channel's real store (src/settings/bridge_sink.h) - the same frames and ops
    # P1's in-memory sink answers, with the native rows going through P3's service instead. SDK-free
    # and run against a real service over a temporary directory, so a full
    # edit -> set -> commit -> read-back -> ack cycle is checked against bytes on disk rather than a
    # mock.
    add_executable(rb_blitz_settings_bridge_service_tests
        tests/settings_bridge_service_tests.cpp
        src/settings/capabilities.cpp
        src/settings/graphics_policy.cpp
        src/settings/model.cpp
        src/settings/schema.cpp
        src/settings/store.cpp
        src/settings/paths.cpp
        src/settings/migration.cpp
        src/settings/cvars.cpp
        src/settings/service.cpp
        src/settings/bridge_sink.cpp
        src/hooks/settings_bridge.cpp
        src/profile/profile.cpp
        src/profile/profile_path.cpp
        src/profile/input_rows.cpp
        src/profile/remap.cpp
        src/profile/gameplay_remap.cpp
    )
    target_include_directories(rb_blitz_settings_bridge_service_tests PRIVATE src)
    add_test(NAME settings_bridge_service COMMAND rb_blitz_settings_bridge_service_tests)

    # P10's menu-compatibility rules (src/settings/menu_compat.h). SDK-free: the hide matrix, the
    # fixed pool, the retired pool-size value and the rename's scope, plus the hide list's own seam
    # (the schema's menu-row choices, where an empty selection differs from no selection at all).
    add_executable(rb_blitz_menu_compat_tests
        tests/menu_compat_tests.cpp
        src/settings/model.cpp
        src/settings/schema.cpp
        src/settings/menu_compat.cpp
    )
    target_include_directories(rb_blitz_menu_compat_tests PRIVATE src)
    add_test(NAME menu_compat COMMAND rb_blitz_menu_compat_tests)

    # P0 of the RhythmVerse store plan (src/store/rhythmverse_client.h): the request body, the
    # response model over the committed captures, the direct-link/archive/length policy and the
    # artist/title matcher. SDK-free and hermetic; the fixtures are tracked under
    # docs/rythmverse-responses/, so the suite needs the project dir rather than a game install.
    add_executable(rb_blitz_store_client_tests
        tests/store_client_tests.cpp
        src/store/rhythmverse_client.cpp
        src/store/store_settings.cpp
    )
    target_include_directories(rb_blitz_store_client_tests PRIVATE
        src
        "${REXSDK_DIR}/thirdparty/inja/third_party/include")
    if(WIN32)
        # The manual `--live-list` probe is the only ctest-adjacent code that touches the network;
        # the suite itself never sends a request.
        target_sources(rb_blitz_store_client_tests PRIVATE src/store/store_http.cpp)
        target_link_libraries(rb_blitz_store_client_tests PRIVATE winhttp)
    endif()
    add_test(NAME store_client
             COMMAND rb_blitz_store_client_tests --project-dir "${CMAKE_CURRENT_SOURCE_DIR}")

    # P2 of the RhythmVerse store plan (src/store/store_payload.h): the `netcache_init` rewrite that
    # points the retail store at a local (host-file) server. SDK-free; the round-trip case compiles
    # and parses the record with the project's own DTA writer, so it links that module too.
    add_executable(rb_blitz_store_payload_tests
        tests/store_payload_tests.cpp
        src/store/store_payload.cpp
        src/ui/song_management_payload.cpp
        src/ui/dtb_author.cpp
        src/ui/menu_options.cpp
    )
    target_include_directories(rb_blitz_store_payload_tests PRIVATE src)
    add_payload_test(store_payload rb_blitz_store_payload_tests)

    # P2's exit needs the writer skeleton (src/store/store_metadata.h): the request names and the
    # front-menu record. The schema is still a guess, so the suite pins the names, the refusals and
    # the compile/parse round trip - never the retail parser, which no boot has reached yet.
    add_executable(rb_blitz_store_metadata_tests
        tests/store_metadata_tests.cpp
        src/store/store_metadata.cpp
        src/store/album_art.cpp
        src/store/rhythmverse_client.cpp
        src/ui/dtb_author.cpp
        src/ui/menu_options.cpp
    )
    target_include_directories(rb_blitz_store_metadata_tests PRIVATE src
        "${REXSDK_DIR}/thirdparty/inja/third_party/include")
    add_test(NAME store_metadata COMMAND rb_blitz_store_metadata_tests)

    # P3's data lane: the text record writers and the serving policy (src/store/store_serve.h).
    # The netcache serves `.dta` as TEXT, so the records a boot is answered with are text - the
    # suite pins the shapes, the refusals, the path rules and the file-over-builtin choice.
    add_executable(rb_blitz_store_serve_tests
        tests/store_serve_tests.cpp
        src/store/store_serve.cpp
        src/store/store_metadata.cpp
        src/store/album_art.cpp
        src/store/rhythmverse_client.cpp
        src/ui/dtb_author.cpp
        src/ui/menu_options.cpp
    )
    target_include_directories(rb_blitz_store_serve_tests PRIVATE src
        "${REXSDK_DIR}/thirdparty/inja/third_party/include")
    add_test(NAME store_serve COMMAND rb_blitz_store_serve_tests)

    # P3's album art (src/assets/texture_codec.h + src/store/album_art.h): the platform texture
    # container, the DXT1/DXT5 block codec, the resampler, the key/path rule, the URL policy and the
    # texture cache. SDK-free and hermetic - the worker that fetches and decodes a cover needs
    # Windows and a network, and everything it decides is pinned here.
    add_executable(rb_blitz_store_art_tests
        tests/store_art_tests.cpp
        src/assets/texture_codec.cpp
        src/store/album_art.cpp
    )
    target_include_directories(rb_blitz_store_art_tests PRIVATE src)
    add_test(NAME store_art COMMAND rb_blitz_store_art_tests)

    # The preboot indicator decodes the installed title's autosave spinner
    # plate without opening a window. The installed-data leg skips when the
    # game files are absent from a source checkout.
    add_executable(rb_blitz_boot_loading_art_tests
        tests/boot_loading_art_tests.cpp
        src/ui/boot_loading_art.cpp
        src/assets/texture_codec.cpp
        src/settings/ultimate_adapter.cpp
        src/ui/dtb_author.cpp
        src/ui/menu_options.cpp)
    target_include_directories(rb_blitz_boot_loading_art_tests PRIVATE src)
    target_compile_definitions(rb_blitz_boot_loading_art_tests PRIVATE
        RBBLITZ_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    add_test(NAME boot_loading_art COMMAND rb_blitz_boot_loading_art_tests)

    add_executable(rb_blitz_button_scheme_tests
        tests/button_scheme_tests.cpp
        src/controller_schemes/schemes.cpp
        src/assets/texture_codec.cpp
        src/assets/input_font_atlas.cpp)
    if(WIN32)
        target_sources(rb_blitz_button_scheme_tests PRIVATE src/controller_schemes/png_wic.cpp)
        target_link_libraries(rb_blitz_button_scheme_tests PRIVATE windowscodecs ole32)
    else()
        target_sources(rb_blitz_button_scheme_tests PRIVATE
            src/controller_schemes/png_wic.cpp src/platform/image_decode_stb.cpp)
        target_include_directories(rb_blitz_button_scheme_tests PRIVATE
            "${REXSDK_DIR}/thirdparty/stb")
    endif()
    target_include_directories(rb_blitz_button_scheme_tests PRIVATE src)
    target_compile_definitions(rb_blitz_button_scheme_tests PRIVATE
        RBBLITZ_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    add_test(NAME button_scheme COMMAND rb_blitz_button_scheme_tests)
    add_test(NAME button_scheme_fingerprints
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/scripts/controllers/verify_controller_texture_fingerprints.py)


    # P3's Downloaded matcher (src/store/store_library.h): the field normalization and the
    # (artist, title) index. Hermetic and SDK-free - the package reader is the builder's half and
    # needs the SDK, while everything the mark decides is in this tuple comparison.
    add_executable(rb_blitz_store_library_tests
        tests/store_library_tests.cpp
        src/store/store_library_index.cpp
        src/store/rhythmverse_client.cpp
    )
    target_include_directories(rb_blitz_store_library_tests PRIVATE src
        "${REXSDK_DIR}/thirdparty/inja/third_party/include")
    add_test(NAME store_library COMMAND rb_blitz_store_library_tests)

    add_executable(rb_blitz_song_management_tests
        tests/song_management_tests.cpp
        src/library/song_management.cpp
        src/store/store_library_index.cpp
        src/store/rhythmverse_client.cpp
        src/util/sha256.cpp
    )
    target_include_directories(rb_blitz_song_management_tests PRIVATE src
        "${REXSDK_DIR}/thirdparty/inja/third_party/include")
    target_link_libraries(rb_blitz_song_management_tests PRIVATE rb_blitz_song_versions)
    add_test(NAME song_management COMMAND rb_blitz_song_management_tests)

    # P5 of the RhythmVerse store plan: the download pipeline. SDK-free and hermetic - the
    # transfer is a fake and the destination is a temporary folder - so the redirect/archive/
    # length/identity policy, the staging and commit rules, the bridge grammar and the job
    # service's queue/cancel/receipt/refresh behaviour all run without a boot or a network.
    add_executable(rb_blitz_store_download_tests
        tests/store_download_tests.cpp
        src/store/store_download.cpp
        src/store/store_install.cpp
        src/store/store_download_service.cpp
        src/store/store_settings.cpp
        src/store/rhythmverse_client.cpp
        src/util/sha256.cpp
    )
    target_include_directories(rb_blitz_store_download_tests PRIVATE
        src
        "${REXSDK_DIR}/thirdparty/inja/third_party/include")
    add_test(NAME store_download COMMAND rb_blitz_store_download_tests)

    # P4 of the RhythmVerse store plan (src/store/store_search.h): the typed field (UTF-8, bounded,
    # one code point per backspace), the key-token transport, the request it becomes, the answer it
    # accepts and the one-bit replies. SDK-free and hermetic: the transport is a submit sink the
    # test counts, so a case can "perform" a request without a socket. The authored key pages are
    # pinned by `settings_screen`, which links the whole surface.
    add_executable(rb_blitz_store_search_tests
        tests/store_search_tests.cpp
        src/store/store_search.cpp
        src/store/store_settings.cpp
        src/store/rhythmverse_client.cpp
    )
    target_include_directories(rb_blitz_store_search_tests PRIVATE
        src
        "${REXSDK_DIR}/thirdparty/inja/third_party/include")
    if(WIN32)
        # The manual `--live-search` arm is the only ctest-adjacent code that touches the network;
        # the suite itself never sends a request (store_client's `--live-list` has the same rule).
        target_sources(rb_blitz_store_search_tests PRIVATE src/store/store_http.cpp)
        target_link_libraries(rb_blitz_store_search_tests PRIVATE winhttp)
    endif()
    add_test(NAME store_search COMMAND rb_blitz_store_search_tests)

    # P7 of the RhythmVerse store plan: the in-memory page cache both store workers share. SDK-free
    # and hermetic - the TTL, the bound, the eviction order and single-flight run on plain data, and
    # the clock is the real one with short windows.
    add_executable(rb_blitz_store_page_cache_tests
        tests/store_page_cache_tests.cpp
        src/store/store_page_cache.cpp
    )
    target_include_directories(rb_blitz_store_page_cache_tests PRIVATE src)
    add_test(NAME store_page_cache COMMAND rb_blitz_store_page_cache_tests)

    # P7's store sentences (src/store/store_catalogue_status.h): the loading line, the empty state
    # and the offline text, with the precedence between them and the window that keeps them inside
    # the store. The credit line they used to include was removed on the owner's request
    # (2026-10-23). SDK-free; the suite shrinks the window to prove expiry.
    add_executable(rb_blitz_store_catalogue_status_tests
        tests/store_catalogue_status_tests.cpp
        src/store/store_catalogue_status.cpp
    )
    target_include_directories(rb_blitz_store_catalogue_status_tests PRIVATE src)
    add_test(NAME store_catalogue_status COMMAND rb_blitz_store_catalogue_status_tests)

    if(APPLE AND NOT RBBLITZ_IOS)
        add_executable(rb_blitz_ios_graphics_cache_tests
            tests/ios_graphics_cache_tests.mm src/platform/ios_graphics_cache.mm)
        target_include_directories(rb_blitz_ios_graphics_cache_tests PRIVATE src tests)
        set_target_properties(rb_blitz_ios_graphics_cache_tests PROPERTIES
            OBJCXX_STANDARD 23 OBJCXX_STANDARD_REQUIRED ON)
        target_compile_options(rb_blitz_ios_graphics_cache_tests PRIVATE -fobjc-arc)
        target_link_libraries(rb_blitz_ios_graphics_cache_tests PRIVATE "-framework Foundation")
        add_test(NAME ios_graphics_cache COMMAND rb_blitz_ios_graphics_cache_tests)

        # Exercise the iOS Foundation transport on macOS without a device or network.
        add_executable(rb_blitz_store_apple_tests
            tests/store_apple_tests.mm
            src/store/store_apple.mm
            src/store/rhythmverse_client.cpp
        )
        target_include_directories(rb_blitz_store_apple_tests PRIVATE src
            "${REXSDK_DIR}/thirdparty/inja/third_party/include")
        set_target_properties(rb_blitz_store_apple_tests PROPERTIES
            OBJCXX_STANDARD 23 OBJCXX_STANDARD_REQUIRED ON)
        target_compile_options(rb_blitz_store_apple_tests PRIVATE
            "$<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>")
        target_link_libraries(rb_blitz_store_apple_tests PRIVATE "-framework Foundation")
        add_test(NAME store_apple COMMAND rb_blitz_store_apple_tests)
    endif()
endif()

# Controller Settings used to be a second executable in this build tree (launcher plan D1). It
# retired on 2026-10-19: every player setting it edited is an in-game Help & Options row, so the
# player-facing executable is rb_blitz.exe; rb_blitz_load_monitor is a headless
# companion that restarts a process which died during song loading.


# Private implementation regressions compile the SDK source they exercise.
# Application/runtime consumers continue to use the installed public interfaces.
if(BUILD_TESTING)
    get_property(RBBLITZ_HOST_TEST_TARGETS DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
    set(RBBLITZ_LAST_STAGED_TEST "")
    foreach(RBBLITZ_TEST_TARGET IN LISTS RBBLITZ_HOST_TEST_TARGETS)
        if(NOT RBBLITZ_TEST_TARGET MATCHES "^rb_blitz_.*_tests$")
            continue()
        endif()
        # Test fixtures compile production sources and their inline display helpers.
        target_link_libraries(${RBBLITZ_TEST_TARGET} PRIVATE "$<LINK_ONLY:rb_blitz_localization>")
        target_include_directories(${RBBLITZ_TEST_TARGET} PRIVATE "${REXSDK_DIR}/src")
        get_target_property(RBBLITZ_TEST_LINKS ${RBBLITZ_TEST_TARGET} LINK_LIBRARIES)
        get_target_property(RBBLITZ_TEST_RUNTIME ${RBBLITZ_TEST_TARGET} REXGLUE_RUNTIME_FILES)
        if(RBBLITZ_TEST_LINKS MATCHES "rex::" AND NOT RBBLITZ_TEST_RUNTIME)
            rexglue_configure_target(${RBBLITZ_TEST_TARGET})
            # Keep the runtime tests in dependency order.
            if(RBBLITZ_LAST_STAGED_TEST)
                add_dependencies(${RBBLITZ_TEST_TARGET} ${RBBLITZ_LAST_STAGED_TEST})
            endif()
            set(RBBLITZ_LAST_STAGED_TEST ${RBBLITZ_TEST_TARGET})
        endif()
    endforeach()
endif()

if(WIN32 AND CMAKE_GENERATOR MATCHES "^Ninja")
    # These targets copy runtime DLLs into a shared output directory after linking.
    set_property(GLOBAL APPEND PROPERTY JOB_POOLS rb_blitz_runtime_stage=1)
    get_property(RBBLITZ_BUILD_TARGETS DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
    foreach(RBBLITZ_BUILD_TARGET IN LISTS RBBLITZ_BUILD_TARGETS)
        get_target_property(RBBLITZ_RUNTIME_FILES ${RBBLITZ_BUILD_TARGET} REXGLUE_RUNTIME_FILES)
        if(RBBLITZ_RUNTIME_FILES)
            set_property(TARGET ${RBBLITZ_BUILD_TARGET} PROPERTY JOB_POOL_LINK rb_blitz_runtime_stage)
        endif()
    endforeach()
endif()
