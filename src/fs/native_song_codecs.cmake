# These static codecs are used only for preparing PC song audio.
enable_language(C)
include(FetchContent)

FetchContent_Declare(ogg
    URL https://codeload.github.com/xiph/ogg/tar.gz/refs/tags/v1.3.6
    URL_HASH SHA256=95b643da661155d79db9de2fca55daed3a8d491039829def246aacb3d9201c81
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    OVERRIDE_FIND_PACKAGE)
FetchContent_Declare(vorbis
    URL https://codeload.github.com/xiph/vorbis/tar.gz/refs/tags/v1.3.7
    URL_HASH SHA256=270c76933d0934e42c5ee0a54a36280e2d87af1de3cc3e584806357e237afd13
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_Declare(opus
    URL https://codeload.github.com/xiph/opus/tar.gz/refs/tags/v1.5.2
    URL_HASH SHA256=9480e329e989f70d69886ded470c7f8cfe6c0667cc4196d4837ac9e668fb7404
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_Declare(rb_blitz_opusfile
    URL https://codeload.github.com/xiph/opusfile/tar.gz/refs/tags/v0.12
    URL_HASH SHA256=a20a1dff1cdf0719d1e995112915e9966debf1470ee26bb31b2f510ccf00ef40
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_Declare(rb_blitz_miniaudio
    URL https://codeload.github.com/mackron/miniaudio/tar.gz/refs/tags/0.11.25
    URL_HASH SHA256=b900edcffe979816e2560a0580b9b1216d674b4f17fbadeca8f777a7f8ab0274
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SOURCE_SUBDIR decoder-only)

block()
    set(CMAKE_POLICY_VERSION_MINIMUM 3.10)
    set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
    set(BUILD_SHARED_LIBS OFF)
    set(BUILD_TESTING OFF)
    set(INSTALL_DOCS OFF)
    set(INSTALL_CMAKE_PACKAGE_MODULE OFF)
    set(INSTALL_PKG_CONFIG_MODULE OFF)
    set(OPUS_PACKAGE_VERSION 1.5.2)
    set(OPUS_INSTALL_CMAKE_CONFIG_MODULE OFF)
    set(OPUS_INSTALL_PKG_CONFIG_MODULE OFF)
    FetchContent_MakeAvailable(ogg vorbis opus)
endblock()
FetchContent_MakeAvailable(rb_blitz_opusfile rb_blitz_miniaudio)

# Only local Ogg Opus streams are exposed. This omits opusfile's HTTP and TLS code.
add_library(rb_blitz_opusfile STATIC
    "${rb_blitz_opusfile_SOURCE_DIR}/src/info.c"
    "${rb_blitz_opusfile_SOURCE_DIR}/src/internal.c"
    "${rb_blitz_opusfile_SOURCE_DIR}/src/opusfile.c"
    "${rb_blitz_opusfile_SOURCE_DIR}/src/stream.c")
target_include_directories(rb_blitz_opusfile SYSTEM PUBLIC "${rb_blitz_opusfile_SOURCE_DIR}/include")
target_link_libraries(rb_blitz_opusfile PUBLIC Opus::opus Ogg::ogg)
if(WIN32)
    target_compile_definitions(rb_blitz_opusfile PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()
if(RBBLITZ_XBOX_UWP)
    # The Store CRT exports the Microsoft spelling of this stdio function.
    target_compile_definitions(rb_blitz_opusfile PRIVATE fdopen=_fdopen)
endif()

add_library(rb_blitz_song_decoder STATIC "${rb_blitz_miniaudio_SOURCE_DIR}/miniaudio.c")
target_include_directories(rb_blitz_song_decoder SYSTEM PUBLIC "${rb_blitz_miniaudio_SOURCE_DIR}")
target_compile_definitions(rb_blitz_song_decoder PUBLIC
    MA_NO_DEVICE_IO MA_NO_ENCODING MA_NO_RESOURCE_MANAGER MA_NO_NODE_GRAPH MA_NO_ENGINE
    MA_NO_THREADING MA_NO_GENERATION MA_NO_RUNTIME_LINKING)
if(RBBLITZ_XBOX_UWP)
    target_compile_definitions(rb_blitz_song_decoder PRIVATE MA_FORCE_UWP)
endif()

if(NOT WIN32)
    target_link_libraries(rb_blitz_song_decoder PUBLIC m)
    target_link_libraries(rb_blitz_opusfile PUBLIC m)
endif()
set_target_properties(ogg vorbis vorbisenc vorbisfile opus rb_blitz_opusfile rb_blitz_song_decoder
    PROPERTIES POSITION_INDEPENDENT_CODE ON)

add_library(rb_blitz_native_song_codecs INTERFACE)
target_link_libraries(rb_blitz_native_song_codecs INTERFACE
    rb_blitz_song_decoder rb_blitz_opusfile vorbisenc vorbisfile)
