# Native driver compilation shares the host's adapter and memory budgets.
foreach(native_test IN ITEMS
    "unit.Native D3D12 cached PSO round trip and rejection preserve ordinary creation"
    "unit.Native Vulkan compute cache survives file persistence and driver reload")
  if(native_test IN_LIST unit_tests_TESTS)
    set_tests_properties("${native_test}" PROPERTIES
      RESOURCE_LOCK rex_native_graphics TIMEOUT 180)
  endif()
endforeach()
