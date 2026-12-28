add_library(rexapu-xaudio2 SHARED xaudio2_audio_driver.cpp)
add_library(rex::apu-xaudio2 ALIAS rexapu-xaudio2)
rexglue_link_host_allocator(rexapu-xaudio2)
set_target_properties(
  rexapu-xaudio2
  PROPERTIES EXPORT_NAME apu-xaudio2
             CXX_VISIBILITY_PRESET hidden
             VISIBILITY_INLINES_HIDDEN ON
)
rexglue_add_version_resource(rexapu-xaudio2 DESCRIPTION "ReXGlue Xbox UWP XAudio2 output")
target_link_libraries(rexapu-xaudio2 PRIVATE rexbase WindowsApp xaudio2)
