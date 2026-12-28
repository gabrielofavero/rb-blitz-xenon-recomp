set_target_properties(rexbase PROPERTIES EXPORT_NAME base)
set_target_properties(rexppc PROPERTIES EXPORT_NAME ppc)
set_target_properties(rexkernel PROPERTIES EXPORT_NAME kernel)
set_target_properties(rexxam PROPERTIES EXPORT_NAME xam)
set_target_properties(rexxbdm PROPERTIES EXPORT_NAME xbdm)
if (TARGET rexcodegen)
  set_target_properties(rexcodegen PROPERTIES EXPORT_NAME codegen)
endif ()
set_target_properties(rexgpu PROPERTIES EXPORT_NAME gpu)

set(REXGLUE_INSTALL_TARGETS
    rexbase
    rexppc
    rexxenos
    rexkernel
    rexxam
    rexxbdm
    rexapp
    rexsdk
    simde
    tlsf
)

set(REXGLUE_MODULE_TARGETS
    rexfilesystem
    rexapu
    rexhid
    rexui
    rexgpu
    rexgpu-xenos-null
)
if (REXGLUE_XBOX_UWP)
  list(APPEND REXGLUE_MODULE_TARGETS rexui-uwp rexapu-xaudio2 rexhid-uwp)
else ()
  list(APPEND REXGLUE_MODULE_TARGETS rexui-sdl3 rexapu-sdl3 rexhid-sdl3)
endif ()
if (REXGLUE_GPU_VULKAN)
  list(APPEND REXGLUE_MODULE_TARGETS rexgpu-xenos-vulkan)
endif ()
if (WIN32 AND NOT REXGLUE_XBOX_UWP)
  list(APPEND REXGLUE_MODULE_TARGETS rexhid-xinput)
endif ()

if (REXGLUE_GPU_D3D12)
  list(APPEND REXGLUE_MODULE_TARGETS rexgpu-xenos-d3d12)
endif ()

if (REXGLUE_ENABLE_TRACY)
  list(APPEND REXGLUE_INSTALL_TARGETS TracyClient)
endif ()
