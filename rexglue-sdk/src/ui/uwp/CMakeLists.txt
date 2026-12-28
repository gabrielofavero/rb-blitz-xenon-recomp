add_library(rexui-uwp SHARED core_window_driver.cpp)
add_library(rex::ui-uwp ALIAS rexui-uwp)
rexglue_link_host_allocator(rexui-uwp)
set_target_properties(rexui-uwp PROPERTIES EXPORT_NAME ui-uwp CXX_VISIBILITY_PRESET hidden
                                          VISIBILITY_INLINES_HIDDEN ON)
target_link_libraries(rexui-uwp PRIVATE rexbase WindowsApp)
rexglue_add_version_resource(rexui-uwp DESCRIPTION "ReXGlue CoreWindow UI")
