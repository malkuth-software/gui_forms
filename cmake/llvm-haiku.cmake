# Haiku R1 x86_64, cross-built on the Linux build host with the pinned LLVM:
# -DCMAKE_TOOLCHAIN_FILE=.../cmake/llvm-haiku.cmake, with the sysroot in
# GUI_FORMS_HAIKU_SYSROOT (cache or environment) or HARNESS_HAIKU_SYSROOT,
# a copy of a Haiku installation's /boot/system/develop and /boot/system/lib
# at the same paths. The target (triple, sysroot, find rules) is
# template_harness's harness/cmake/llvm-haiku-target.cmake, beside this
# checkout; the compiler and linker are this directory's llvm.cmake.
#
# The C++ runtime is Haiku's own libstdc++ (cmake/llvm.cmake), shared: the
# Application Kit (libbe) is built with gcc against it, and its classes are
# what the Haiku host derives from, so a second C++ runtime in the process
# would split operator new, the exception machinery and type information
# across the kit boundary.
if(GUI_FORMS_HAIKU_SYSROOT)
    set(HARNESS_HAIKU_SYSROOT "${GUI_FORMS_HAIKU_SYSROOT}")
elseif(DEFINED ENV{GUI_FORMS_HAIKU_SYSROOT})
    set(HARNESS_HAIKU_SYSROOT "$ENV{GUI_FORMS_HAIKU_SYSROOT}")
endif()
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES GUI_FORMS_HAIKU_SYSROOT)
set(ENV{HARNESS_ENV_PREFIX} GUI_FORMS)
cmake_path(GET CMAKE_CURRENT_LIST_DIR PARENT_PATH _gf_checkout)
cmake_path(GET _gf_checkout PARENT_PATH _gf_workspace)
set(_gf_haiku_target_file "${_gf_workspace}/template_harness/harness/cmake/llvm-haiku-target.cmake")
if(NOT EXISTS "${_gf_haiku_target_file}")
    message(FATAL_ERROR "A Haiku build reads the target from template_harness's "
                        "harness/cmake/llvm-haiku-target.cmake, and there is none at ${_gf_haiku_target_file}: "
                        "put template_harness beside this checkout at a commit with it")
endif()
include("${_gf_haiku_target_file}")
# CMake's Haiku platform module names no linker types.
set(CMAKE_C_USING_LINKER_LLD "-fuse-ld=lld")
set(CMAKE_CXX_USING_LINKER_LLD "-fuse-ld=lld")
set(CMAKE_ASM_USING_LINKER_LLD "-fuse-ld=lld")
include("${CMAKE_CURRENT_LIST_DIR}/llvm.cmake")
