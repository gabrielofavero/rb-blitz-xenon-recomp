add_library(rexhid-uwp SHARED uwp_input_driver.cpp)
add_library(rex::hid-uwp ALIAS rexhid-uwp)
rexglue_link_host_allocator(rexhid-uwp)
set_target_properties(
  rexhid-uwp
  PROPERTIES EXPORT_NAME hid-uwp
             CXX_VISIBILITY_PRESET hidden
             VISIBILITY_INLINES_HIDDEN ON
)
rexglue_add_version_resource(rexhid-uwp DESCRIPTION "ReXGlue Xbox UWP gamepads")
target_compile_definitions(rexhid-uwp PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(rexhid-uwp PRIVATE rexbase WindowsApp)
