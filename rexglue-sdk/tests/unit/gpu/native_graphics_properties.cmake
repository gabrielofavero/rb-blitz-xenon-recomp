# Device-wide compilation and memory budgets are shared across native fixtures.
foreach(native_test IN ITEMS
    "unit.Native graphics preparation reopens empty storage without claiming coverage"
    "unit.Native Vulkan storage preserves unsupported records before a corrupt tail"
    "unit.Native graphics preparation reopens a validated nonempty cache"
    "unit.Native texture conversion reads GPU contents in every component mode")
  if(native_test IN_LIST unit_tests_TESTS)
    set_tests_properties("${native_test}" PROPERTIES
      RESOURCE_LOCK rex_native_graphics TIMEOUT 180)
  endif()
endforeach()

# The nonempty case runs two generations for each compiled backend. Keep each
# generation's three-minute assertion budget, plus three minutes for all native
# initialization, cache copying and driver shutdown outside those loops.
set(_rex_nonempty_test "unit.Native graphics preparation reopens a validated nonempty cache")
if(_rex_nonempty_test IN_LIST unit_tests_TESTS)
  math(EXPR _rex_nonempty_timeout "@REX_NATIVE_PREPARATION_BACKEND_COUNT@ * 2 * 180 + 180")
  set_tests_properties("${_rex_nonempty_test}" PROPERTIES TIMEOUT "${_rex_nonempty_timeout}")
endif()
