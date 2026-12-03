# SPDX-License-Identifier: GPL-2.0-only
include_guard(GLOBAL)

find_package(Python3 3.11 COMPONENTS Interpreter REQUIRED)
get_filename_component(_blitz_translation_root "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set(_blitz_translation_dir "${_blitz_translation_root}/assets/translations")
set(_blitz_translation_script "${_blitz_translation_root}/scripts/assets/translation_catalog.py")
set(_blitz_translation_generated "${CMAKE_CURRENT_BINARY_DIR}/localization/translation_catalog.inc")
foreach(_blitz_locale eng fre deu ita esl ptb)
    list(APPEND _blitz_translation_inputs "${_blitz_translation_dir}/${_blitz_locale}.toml")
endforeach()
add_custom_command(OUTPUT "${_blitz_translation_generated}"
    COMMAND "${Python3_EXECUTABLE}" -B "${_blitz_translation_script}"
        --catalog-dir "${_blitz_translation_dir}" --output "${_blitz_translation_generated}"
    DEPENDS "${_blitz_translation_script}" ${_blitz_translation_inputs}
        "${_blitz_translation_root}/src/loading/loading_text_overrides.inc"
    COMMENT "Validating and embedding translation catalogs"
    VERBATIM)
add_library(rb_blitz_localization STATIC "${_blitz_translation_root}/src/localization/catalog.cpp"
    "${_blitz_translation_root}/src/loading/loading_text.cpp"
    "${_blitz_translation_generated}")
target_compile_features(rb_blitz_localization PUBLIC cxx_std_20)
set_target_properties(rb_blitz_localization PROPERTIES
    POSITION_INDEPENDENT_CODE ON CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN YES)
target_include_directories(rb_blitz_localization PUBLIC "${_blitz_translation_root}/src"
    PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/localization")
