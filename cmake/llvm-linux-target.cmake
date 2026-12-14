# A Linux build for another target than the machine's: the Linux build host
# cross-compiles linux-arm64 (aarch64-linux-gnu) for the arm64 test host,
# which runs what it receives (tools/ci_build.py --cross-pack, --run-pack).
# tools/toolkit_configure.py toolchain_options passes this file, with
# -DGUI_FORMS_LINUX_TARGET=<x64|arm64>, when GUI_FORMS_LINUX_TARGET names a
# target other than the machine.
#
# The target's parts are template_harness's (harness/cmake/llvm-linux-target.cmake,
# found in the template_harness checkout beside this one, as
# cmake/llvm.cmake finds pinned_lld.py): the triple, the sysroot
# (GUI_FORMS_LINUX_SYSROOT, cache or environment, else the build host's
# toolchain volume, $GF_TOOLCHAIN/targets/linux-<arch>/sysroot) and
# pkg-config inside it. Then cmake/llvm.cmake, as for every Linux build: lld,
# and the harness's static libc++ for the target in GUI_FORMS_LLVM_RUNTIME
# (llvm-23.1.7-linux-aarch64-glibc). The build-time tools come from a
# native build of the same commit (GUI_FORMS_HOST_TOOLS_DIR, cmake/HostTools.cmake).
if(GUI_FORMS_LINUX_TARGET)
    set(HARNESS_LINUX_TARGET "${GUI_FORMS_LINUX_TARGET}")
endif()
if(GUI_FORMS_LINUX_SYSROOT)
    set(HARNESS_LINUX_SYSROOT "${GUI_FORMS_LINUX_SYSROOT}")
endif()
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES GUI_FORMS_LINUX_TARGET GUI_FORMS_LINUX_SYSROOT)
# The harness file reads <HARNESS_ENV_PREFIX>_LINUX_TARGET and _LINUX_SYSROOT
# from the environment too, so try_compile's projects see the same target.
set(ENV{HARNESS_ENV_PREFIX} GUI_FORMS)
cmake_path(GET CMAKE_CURRENT_LIST_DIR PARENT_PATH _gf_checkout)
cmake_path(GET _gf_checkout PARENT_PATH _gf_workspace)
set(_gf_linux_target_file "${_gf_workspace}/template_harness/harness/cmake/llvm-linux-target.cmake")
if(NOT EXISTS "${_gf_linux_target_file}")
    message(FATAL_ERROR "A Linux cross build reads the target from template_harness's "
                        "harness/cmake/llvm-linux-target.cmake, and there is none at ${_gf_linux_target_file}: "
                        "put template_harness beside this checkout at the commit harness.lock pins")
endif()
include("${_gf_linux_target_file}")
include("${CMAKE_CURRENT_LIST_DIR}/llvm.cmake")
