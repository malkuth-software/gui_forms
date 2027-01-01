# The Emscripten toolchain for GUI.Forms' web host (GUI_FORMS_ENABLE_WEB_HOST),
# pinned to one emsdk release. Pass it to the provider and every consumer:
#
#   cmake -S . -B .build/web -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/emscripten.cmake
#
# The emsdk is found through GUI_FORMS_EMSDK (a cache entry or the environment)
# or EMSDK (set by emsdk_env.sh); no path is written here (on the M4, STXlib's
# integrator installs the release once and supplies its root). It must be the
# pinned release, with its
# upstream/emscripten tree. Emscripten's clang is its own snapshot, so the
# emsdk release, not LLVM 23.1, is the compiler contract on this target
# (CMakeLists.txt skips the LLVM 23.1 check only under this file).
#
# The flags every translation unit takes, the stx package's included (it is
# built with this file and these flags, cmake/Stx.cmake):
#   -pthread             the application runs on a worker thread
#                        (PROXY_TO_PTHREAD) and the engine's pools are threads;
#                        not in the static build (GUI_FORMS_WEB_STATIC,
#                        cmake/WebStatic.cmake), which has one thread
#   -msimd128            WebAssembly's 128-bit SIMD, and the only SIMD flag:
#                        no target passes -msse*, so no x86 intrinsic path or
#                        Emscripten's SSE emulation is compiled (stx_skia
#                        docs/ISA_PROFILES.md, "SIMD paths")
#   -fwasm-exceptions    native WebAssembly exceptions (no JavaScript
#                        exception emulation, no Asyncify)
#   -sSUPPORT_LONGJMP=wasm  setjmp and longjmp through the same mechanism
#
# The target is wasm32 (no -m64, no MEMORY64). The pthread pool's link flags
# (PTHREAD_POOL_SIZE, PTHREAD_POOL_SIZE_STRICT) are STXlib's web profile's,
# not set here or by the host; the host keeps PROXY_TO_PTHREAD
# (CMakeLists.txt). The allocator is Emscripten's own (no mimalloc).
set(GUI_FORMS_EMSDK_VERSION "7.0.3" CACHE INTERNAL "The emsdk release GUI.Forms' web host is built with")

set(_gf_emsdk "")
if(DEFINED GUI_FORMS_EMSDK AND NOT GUI_FORMS_EMSDK STREQUAL "")
    set(_gf_emsdk "${GUI_FORMS_EMSDK}")
elseif(DEFINED ENV{GUI_FORMS_EMSDK})
    set(_gf_emsdk "$ENV{GUI_FORMS_EMSDK}")
elseif(DEFINED ENV{EMSDK})
    set(_gf_emsdk "$ENV{EMSDK}")
endif()
if(_gf_emsdk STREQUAL "")
    message(FATAL_ERROR "Set GUI_FORMS_EMSDK (or source emsdk_env.sh) to emsdk ${GUI_FORMS_EMSDK_VERSION}")
endif()
file(TO_CMAKE_PATH "${_gf_emsdk}" _gf_emsdk)
set(GUI_FORMS_EMSDK "${_gf_emsdk}" CACHE PATH "The emsdk directory (emsdk ${GUI_FORMS_EMSDK_VERSION})")

set(_gf_emscripten "${_gf_emsdk}/upstream/emscripten")
set(_gf_version_file "${_gf_emscripten}/emscripten-version.txt")
if(NOT EXISTS "${_gf_version_file}")
    message(FATAL_ERROR "${_gf_emsdk} holds no upstream/emscripten tree (activate emsdk ${GUI_FORMS_EMSDK_VERSION})")
endif()
# The file holds the version in quotes: "7.0.3".
file(READ "${_gf_version_file}" _gf_version_text)
string(REGEX MATCH "[0-9]+\\.[0-9]+\\.[0-9]+" _gf_version "${_gf_version_text}")
if(NOT _gf_version STREQUAL GUI_FORMS_EMSDK_VERSION)
    message(FATAL_ERROR "GUI.Forms' web host needs emsdk ${GUI_FORMS_EMSDK_VERSION}; ${_gf_emsdk} is ${_gf_version}")
endif()

# GUI.Forms' patches to the release (tools/emsdk-patches): the emsdk must
# carry exactly these, which tools/web_ci.sh emsdk applies and records by
# their key (the SHA-256 of the patches in name order, concatenated, as
# web_ci.sh computes it), so every machine links the same bytes. With no
# patches the key is "none" and any emsdk of the release serves.
file(GLOB _gf_emsdk_patches LIST_DIRECTORIES false "${CMAKE_CURRENT_LIST_DIR}/../tools/emsdk-patches/*.patch")
list(SORT _gf_emsdk_patches)
set(_gf_emsdk_patch_key "none")
if(_gf_emsdk_patches)
    set(_gf_emsdk_patch_text "")
    foreach(_gf_emsdk_patch IN LISTS _gf_emsdk_patches)
        file(READ "${_gf_emsdk_patch}" _gf_emsdk_patch_one)
        string(APPEND _gf_emsdk_patch_text "${_gf_emsdk_patch_one}")
    endforeach()
    string(SHA256 _gf_emsdk_patch_key "${_gf_emsdk_patch_text}")
endif()
set(_gf_emsdk_recorded_key "none")
if(EXISTS "${_gf_emsdk}/.gui-forms-patches/key")
    file(STRINGS "${_gf_emsdk}/.gui-forms-patches/key" _gf_emsdk_recorded_key LIMIT_COUNT 1)
endif()
if(NOT _gf_emsdk_recorded_key STREQUAL _gf_emsdk_patch_key)
    message(FATAL_ERROR "${_gf_emsdk} carries emsdk patches ${_gf_emsdk_recorded_key}, not this checkout's "
                        "${_gf_emsdk_patch_key}: run tools/web_ci.sh emsdk ${_gf_emsdk}")
endif()

# Emscripten makes EMSDK_PYTHON absolute against each emcc's working
# directory, so a relative value (python3) breaks the nested emcc that fills
# an empty cache, and every compile check of a dependency then fails
# silently. Name the interpreter by its full path, or leave the variable unset.
if(DEFINED ENV{EMSDK_PYTHON} AND NOT "$ENV{EMSDK_PYTHON}" STREQUAL "" AND NOT IS_ABSOLUTE "$ENV{EMSDK_PYTHON}")
    message(FATAL_ERROR "EMSDK_PYTHON is $ENV{EMSDK_PYTHON}; give its full path (for example /usr/bin/python3) or unset it")
endif()

# The packages this build links are its own builds, outside the emsdk's
# sysroot: the stx package (cmake/Stx.cmake, <build>/stx-package) and STXlib
# inside it, and a consumer's GUIForms. Emscripten's platform file re-roots
# find_package() under the sysroot only (CMAKE_FIND_ROOT_PATH_MODE_PACKAGE
# ONLY) unless the mode is set first, and Stx.cmake's find_package(stxlib)
# then found nothing; BOTH searches the given paths as well as the sysroot.
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE BOTH)
include("${_gf_emscripten}/cmake/Modules/Platform/Emscripten.cmake")

# The Node the build runs its own JavaScript with (cmake/web_brotli.js, from
# web_precompress.cmake): the emsdk's, which every web build has, whatever
# PATH holds.
file(GLOB _gf_nodes "${_gf_emsdk}/node/*/bin/node" "${_gf_emsdk}/node/*/bin/node.exe")
list(SORT _gf_nodes)
list(LENGTH _gf_nodes _gf_node_count)
if(_gf_node_count EQUAL 0)
    message(FATAL_ERROR "${_gf_emsdk} holds no node/<version>/bin/node (activate emsdk ${GUI_FORMS_EMSDK_VERSION})")
endif()
list(GET _gf_nodes -1 _gf_node)
set(GUI_FORMS_WEB_NODE "${_gf_node}" CACHE FILEPATH "The emsdk's Node, which the web build's own scripts run on")

# The static web build (GUI_FORMS_WEB_STATIC, cmake/WebStatic.cmake) has one
# thread: no -pthread, so no shared memory and no workers. Read from the
# cache, and passed on to try_compile projects and the stx package.
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES GUI_FORMS_WEB_STATIC)
if(GUI_FORMS_WEB_STATIC)
    set(_gf_web_flags "-msimd128 -fwasm-exceptions -sSUPPORT_LONGJMP=wasm")
else()
    set(_gf_web_flags "-pthread -msimd128 -fwasm-exceptions -sSUPPORT_LONGJMP=wasm")
endif()
set(CMAKE_C_FLAGS_INIT "${_gf_web_flags}")
set(CMAKE_CXX_FLAGS_INIT "${_gf_web_flags}")
set(CMAKE_EXE_LINKER_FLAGS_INIT "${_gf_web_flags}")
