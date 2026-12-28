# rexglue_add_codegen(<target>
#                     MANIFEST <manifest>
#                     OUTPUT_DIR <folder>
#                     WORKING_DIRECTORY <folder>
#                     TOOL <command...>
#                     [MAX_FILE_SIZE <bytes>]
#                     [SOURCES <files...>])
# Runs the codegen tool as a build step. The step reruns when a listed input of the depfile
# changes or when MAX_FILE_SIZE changes. SOURCES are the generated files the step is ordered
# before. The step also writes sources.cmake, which is a configure dependency, so a run that
# changes the list of sources regenerates the build files before anything compiles them.
function (rexglue_add_codegen target_name)
  cmake_parse_arguments(
    PARSE_ARGV 1 ARG "" "MANIFEST;OUTPUT_DIR;WORKING_DIRECTORY;MAX_FILE_SIZE" "TOOL;SOURCES"
  )
  set(stamp "${ARG_OUTPUT_DIR}/codegen.build.stamp")
  set(source_list "${ARG_OUTPUT_DIR}/sources.cmake")
  # A missing configure dependency is omitted from the generated build system. Watch a
  # separate existing marker, never an empty sources.cmake that could look like valid output.
  set(configure_stamp "${ARG_OUTPUT_DIR}/codegen.configure.stamp")
  file(MAKE_DIRECTORY "${ARG_OUTPUT_DIR}")
  if (NOT EXISTS "${configure_stamp}")
    file(WRITE "${configure_stamp}" "Codegen metadata dependency.\n")
  endif ()
  set(size_option "")
  if (ARG_MAX_FILE_SIZE)
    set(size_option "--max_file_size_bytes=${ARG_MAX_FILE_SIZE}")
  endif ()
  add_custom_command(
    OUTPUT "${stamp}" "${source_list}" "${configure_stamp}" ${ARG_SOURCES}
    COMMAND ${ARG_TOOL} codegen "${ARG_MANIFEST}" ${size_option}
    # Only a scheduled codegen run touches the marker. Ninja completes this producer
    # before checking whether its build files need regeneration, including a first build.
    COMMAND ${CMAKE_COMMAND} -E touch "${configure_stamp}"
    DEPFILE "${ARG_OUTPUT_DIR}/codegen.d"
    WORKING_DIRECTORY "${ARG_WORKING_DIRECTORY}"
    COMMENT "Generating recompiled code for ${target_name}"
    VERBATIM
  )
  add_custom_target(
    ${target_name}
    COMMENT "Checking recompiled code for ${target_name}"
    DEPENDS "${stamp}"
  )
  set_property(
    DIRECTORY
    APPEND
    PROPERTY CMAKE_CONFIGURE_DEPENDS "${source_list}" "${configure_stamp}"
  )
endfunction ()
