# A FreeBSD build (freebsd-arm64, freebsd-x64), cross-compiled on the Linux
# build host (the NUC) or the M4 with the pinned LLVM: the NUC compiles it and
# a FreeBSD test host runs what it receives (template_harness
# runner/freebsd-pi: the Raspberry Pi 4 appliance, the amd64 VM). There is no
# FreeBSD build host. tools/toolkit_configure.py toolchain_options passes this
# file, with -DGUI_FORMS_FREEBSD_TARGET=<x64|arm64>, when
# GUI_FORMS_FREEBSD_TARGET is set.
#
# The target's parts are template_harness's (harness/cmake/llvm-freebsd-target.cmake,
# in the template_harness checkout beside this one): CMAKE_SYSTEM_NAME
# FreeBSD, the triple (*-unknown-freebsd15.2) and the sysroot
# (GUI_FORMS_FREEBSD_SYSROOT, cache or environment, else the build host's
# toolchain volume, $GF_TOOLCHAIN/targets/freebsd-<arch>/sysroot; pinned in
# harness/toolchain.lock [freebsd_sysroot]). Then cmake/llvm.cmake, as for
# a Linux build: lld, and libc++ 23 linked statically from
# GUI_FORMS_LLVM_RUNTIME (llvm-23.1.7-freebsd-<processor>), never the base's
# libc++ 21 over libcxxrt: GUI.Forms builds against libc++ 23 on every
# platform (owner decision, 2026-11-15), and CMakeLists.txt refuses another.
# The build-time tools come from a native build of the same commit
# (GUI_FORMS_HOST_TOOLS_DIR, cmake/HostTools.cmake).
if(GUI_FORMS_FREEBSD_TARGET)
    set(HARNESS_FREEBSD_TARGET "${GUI_FORMS_FREEBSD_TARGET}")
endif()
if(GUI_FORMS_FREEBSD_SYSROOT)
    set(HARNESS_FREEBSD_SYSROOT "${GUI_FORMS_FREEBSD_SYSROOT}")
endif()
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES GUI_FORMS_FREEBSD_TARGET GUI_FORMS_FREEBSD_SYSROOT)
# The harness file reads <HARNESS_ENV_PREFIX>_FREEBSD_TARGET and _FREEBSD_SYSROOT
# from the environment too, so try_compile's projects see the same target.
set(ENV{HARNESS_ENV_PREFIX} GUI_FORMS)
cmake_path(GET CMAKE_CURRENT_LIST_DIR PARENT_PATH _gf_checkout)
cmake_path(GET _gf_checkout PARENT_PATH _gf_workspace)
set(_gf_freebsd_target_file "${_gf_workspace}/template_harness/harness/cmake/llvm-freebsd-target.cmake")
if(NOT EXISTS "${_gf_freebsd_target_file}")
    message(FATAL_ERROR "A FreeBSD build reads the target from template_harness's "
                        "harness/cmake/llvm-freebsd-target.cmake, and there is none at ${_gf_freebsd_target_file}: "
                        "put template_harness beside this checkout at the commit harness.lock pins")
endif()
include("${_gf_freebsd_target_file}")
include("${CMAKE_CURRENT_LIST_DIR}/llvm.cmake")
