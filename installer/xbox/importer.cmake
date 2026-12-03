# The Xbox title ships precompiled code and imports verified game data at first launch.
set(_xbox_import_config "${CMAKE_CURRENT_BINARY_DIR}/xbox-import-config")
set(_xbox_import_embed "${RBBLITZ_HOST_BUILD_DIR}/rb_blitz_native_embed_config.exe")
add_custom_command(
    OUTPUT "${_xbox_import_config}/embedded_config.h"
    COMMAND "${_xbox_import_embed}"
        --pins "${CMAKE_CURRENT_SOURCE_DIR}/installer/config/pins.toml"
        --game-fingerprints "${CMAKE_CURRENT_SOURCE_DIR}/config/game_fingerprints.toml"
        --ultimate-fingerprints "${CMAKE_CURRENT_SOURCE_DIR}/installer/config/ultimate_fingerprints.toml"
        --header "${_xbox_import_config}/embedded_config.h"
        --ispp "${_xbox_import_config}/pins.iss"
        --update-manifest "${_xbox_import_config}/update.toml"
    DEPENDS "${_xbox_import_embed}" installer/config/pins.toml config/game_fingerprints.toml
        installer/config/ultimate_fingerprints.toml
    VERBATIM)

add_library(rb_blitz_xbox_import_core STATIC
    installer/ios/import_session.cpp
    installer/src/game_import_core.cpp
    installer/src/ultimate_import_core.cpp
    installer/src/config.cpp
    installer/src/stfs.cpp
    installer/src/inflate.cpp
    installer/src/zip.cpp
    installer/src/util.cpp
    src/util/game_fingerprint.cpp
    src/util/sha256.cpp
    "${_xbox_import_config}/embedded_config.h")
target_include_directories(rb_blitz_xbox_import_core PRIVATE installer/src installer/ios
    src "${_xbox_import_config}")
target_sources(rb_blitz PRIVATE src/platform/xbox_importer.cpp src/platform/xbox_ultimate_download.cpp)
set_property(SOURCE src/platform/xbox_importer.cpp src/platform/xbox_ultimate_download.cpp
    APPEND PROPERTY INCLUDE_DIRECTORIES
    "${CMAKE_CURRENT_SOURCE_DIR}/installer/src" "${CMAKE_CURRENT_SOURCE_DIR}/installer/ios")
target_link_libraries(rb_blitz PRIVATE rb_blitz_xbox_import_core)
