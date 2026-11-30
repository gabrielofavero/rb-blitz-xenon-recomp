cmake_minimum_required(VERSION 3.25)
project(rb_blitz_xbox_probe LANGUAGES CXX)

if(NOT CMAKE_SYSTEM_NAME STREQUAL "WindowsStore"
   OR NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang"
   OR NOT CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC"
   OR CMAKE_CXX_COMPILER_VERSION VERSION_LESS 20
   OR NOT CMAKE_CXX_COMPILER_ARCHITECTURE_ID STREQUAL "x64")
    message(FATAL_ERROR "The Xbox probe requires x64 WindowsStore and clang-cl 20 or newer")
endif()

string(REGEX REPLACE "[/\\\\]+$" "" XBOX_SDK_VERSION "$ENV{WindowsSDKVersion}")
set(XBOX_SDK_INCLUDE "$ENV{WindowsSdkDir}/Include/${XBOX_SDK_VERSION}")
if(XBOX_SDK_VERSION VERSION_LESS 10.0.22621.0
   OR NOT EXISTS "${XBOX_SDK_INCLUDE}/cppwinrt/winrt/Windows.ApplicationModel.Core.h")
    message(FATAL_ERROR "Initialize a Visual Studio x64 Store shell with Windows SDK 22621 or newer")
endif()

add_executable(rb_blitz_xbox_probe WIN32
    probe.cpp
    probe_audio.cpp
    probe_memory.cpp
    probe_presenter.cpp
    probe_storage.cpp)
add_library(rb_blitz_xbox_probe_module SHARED probe_module.cpp)
add_dependencies(rb_blitz_xbox_probe rb_blitz_xbox_probe_module)
target_compile_features(rb_blitz_xbox_probe PRIVATE cxx_std_20)
target_compile_definitions(rb_blitz_xbox_probe PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX
    WINAPI_FAMILY=WINAPI_FAMILY_APP)
target_include_directories(rb_blitz_xbox_probe SYSTEM PRIVATE "${XBOX_SDK_INCLUDE}/cppwinrt")
target_link_options(rb_blitz_xbox_probe PRIVATE /APPCONTAINER)
target_link_libraries(rb_blitz_xbox_probe PRIVATE WindowsApp d3d12 dxgi xaudio2)
