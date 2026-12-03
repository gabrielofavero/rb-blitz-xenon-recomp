# The setup library can be loaded without starting SDL or the recompiled title.
set(_android_root "${CMAKE_CURRENT_LIST_DIR}/../..")
set(_android_embed "${RBBLITZ_HOST_BUILD_DIR}/rb_blitz_native_embed_config")
if(CMAKE_HOST_WIN32)
    string(APPEND _android_embed ".exe")
endif()
if(NOT EXISTS "${_android_embed}")
    message(FATAL_ERROR "Build the host rb_blitz_native_embed_config tool first: ${_android_embed}")
endif()

set(_android_config "${CMAKE_CURRENT_BINARY_DIR}/android-import-config")
add_custom_command(
    OUTPUT "${_android_config}/embedded_config.h"
    COMMAND "${_android_embed}"
        --pins "${_android_root}/installer/config/pins.toml"
        --game-fingerprints "${_android_root}/config/game_fingerprints.toml"
        --ultimate-fingerprints "${_android_root}/installer/config/ultimate_fingerprints.toml"
        --header "${_android_config}/embedded_config.h"
        --ispp "${_android_config}/pins.iss"
        --update-manifest "${_android_config}/update.toml"
    DEPENDS "${_android_embed}" "${_android_root}/installer/config/pins.toml"
        "${_android_root}/config/game_fingerprints.toml"
        "${_android_root}/installer/config/ultimate_fingerprints.toml"
    VERBATIM)

add_library(blitz_setup SHARED
    "${_android_root}/src/platform/android_importer.cpp"
    "${_android_root}/installer/ios/import_session.cpp"
    "${_android_root}/installer/src/game_import_core.cpp"
    "${_android_root}/installer/src/ultimate_import_core.cpp"
    "${_android_root}/installer/src/config.cpp"
    "${_android_root}/installer/src/stfs.cpp"
    "${_android_root}/installer/src/inflate.cpp"
    "${_android_root}/installer/src/zip.cpp"
    "${_android_root}/installer/src/util.cpp"
    "${_android_root}/src/util/game_fingerprint.cpp"
    "${_android_root}/src/util/sha256.cpp"
    "${_android_config}/embedded_config.h")
target_include_directories(blitz_setup PRIVATE "${_android_root}/installer/src"
    "${_android_root}/installer/ios" "${_android_root}/src" "${_android_config}")
target_compile_features(blitz_setup PRIVATE cxx_std_20)
target_link_libraries(blitz_setup PRIVATE rb_blitz_localization)
set_target_properties(blitz_setup PROPERTIES CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN YES)
if(TARGET rb_blitz)
    target_sources(rb_blitz PRIVATE "${_android_root}/src/platform/android_song_import.cpp")
endif()
