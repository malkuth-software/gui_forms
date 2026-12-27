# A glibc Linux build (linux-x64, linux-arm64) from a sysroot, on a Mac or a
# Linux machine: the same input on every host, so the outputs can be compared
# byte for byte. A Linux machine's own build is cmake/llvm.cmake alone.
#
# GUI_FORMS_LINUX_TARGET (x64 or arm64) and GUI_FORMS_LINUX_SYSROOT, cache or
# environment; the environment reaches the stx package's nested build. The
# target's parts are template_harness's (harness/cmake/llvm-linux-target.cmake,
# in the checkout beside this one); the C++ runtime is GUI_FORMS_LLVM_RUNTIME,
# built for the target (llvm-23.1.7-linux-<processor>-glibc); the build-time
# tools come from a native build (GUI_FORMS_HOST_TOOLS_DIR, cmake/HostTools.cmake).
foreach(_gf_setting IN ITEMS LINUX_TARGET LINUX_SYSROOT)
    if(GUI_FORMS_${_gf_setting})
        set(HARNESS_${_gf_setting} "${GUI_FORMS_${_gf_setting}}")
        set(ENV{GUI_FORMS_${_gf_setting}} "${GUI_FORMS_${_gf_setting}}")
    endif()
endforeach()
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES GUI_FORMS_LINUX_TARGET GUI_FORMS_LINUX_SYSROOT)
set(ENV{HARNESS_ENV_PREFIX} GUI_FORMS)
cmake_path(GET CMAKE_CURRENT_LIST_DIR PARENT_PATH _gf_checkout)
cmake_path(GET _gf_checkout PARENT_PATH _gf_workspace)
set(_gf_linux_target_file "${_gf_workspace}/template_harness/harness/cmake/llvm-linux-target.cmake")
if(NOT EXISTS "${_gf_linux_target_file}")
    message(FATAL_ERROR "A Linux build from a sysroot reads the target from template_harness's "
                        "harness/cmake/llvm-linux-target.cmake, and there is none at ${_gf_linux_target_file}: "
                        "put template_harness beside this checkout at the commit harness.lock pins")
endif()
include("${_gf_linux_target_file}")
include("${CMAKE_CURRENT_LIST_DIR}/llvm.cmake")
