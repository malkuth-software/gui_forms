cmake_minimum_required(VERSION 3.25)
# The stx package: everything GUI.Forms builds from the stx source, built once
# per stx commit, toolchain and configuration and then only linked
# (cmake/Stx.cmake builds it at configure time, or consumes one already built
# through GUI_FORMS_STX_PREFIX or a restored GUI_FORMS_STX_PACKAGE_DIR).
#
# Inputs:
# - GUI_FORMS_STX_SOURCE_DIR, an stx checkout (stx.lock's commit, or a local
#   checkout in lockstep development);
# - GUI_FORMS_STX_PACKAGE_SKIA: ON builds stx_skia whole, OFF only its red/blue
#   swap kernel (GUI_FORMS_ENABLE_SKIA=OFF);
# - STX_WITH_VORBIS, passed to the stx root as is;
# - the compilers, build type, flags and toolchain file, which Stx.cmake passes
#   from GUI.Forms' own configure, so every object is compiled as it was when
#   GUI.Forms built these sources itself.
#
# Outputs: two install components, each a relocatable prefix of its own.
# - `stx`: the stx libraries (stx_zlib, stx_png, stx_raster3d, stx_rtf2md, stx_fontpack, stx_json and, when
#   asked, stx_vorbis) and STXlib (stxlib::algorithms with its boundary and
#   state, and its licences) exactly as the stx root installs
#   them. Stx.cmake installs it at <package>/stx, and the SDK carries that
#   prefix whole, as it did before this package existed.
# - `build`: what only the GUI.Forms build links, installed at <package>/build
#   and never copied into the SDK whole: the stx_skia package (stx_skia::stx_skia
#   and stx_skia::swizzle), its headers, and the data the GUI.Forms build and its packages read from the
#   stx source otherwise: share/stx_text/rtf2md_corpus (the markdown corpus
#   test) and share/stx_text/notices (each licence the programs ship, at its
#   path in the stx source; packaging/licenses.json). Markdown, bidi, line
#   breaking and script runs are STXlib's (stxlib::markdown and
#   stxlib::textlayout, in stxlib::algorithms) since 2026-11-16.
#
# The install components follow CMAKE_INSTALL_DEFAULT_COMPONENT_NAME, which
# every install() call without a COMPONENT takes at the point it is made: the
# stx root's calls are made under `stx` and everything below under `build`.
project(gui_forms_stx_package LANGUAGES C CXX)

if(NOT DEFINED GUI_FORMS_STX_SOURCE_DIR OR NOT EXISTS "${GUI_FORMS_STX_SOURCE_DIR}/stx_zlib/CMakeLists.txt")
    message(FATAL_ERROR "GUI_FORMS_STX_SOURCE_DIR must name an stx checkout")
endif()
option(GUI_FORMS_STX_PACKAGE_SKIA "Build stx_skia whole (OFF: only its red/blue swap kernel)" ON)
set(_stx_third_party "${GUI_FORMS_STX_SOURCE_DIR}/third_party")
get_filename_component(_stx_gui_cmake "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# As in GUI.Forms' CMakeLists.txt: the first configure prefers -pthread, so
# a reconfigure does not change it (HarfBuzz cached it, until 2026-11-16).
set(THREADS_PREFER_PTHREAD_FLAG ON)
find_package(Threads REQUIRED)
include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
# As in GUI.Forms' CMakeLists.txt: Windows executables link their runtimes
# statically (the package builds none today). The MSVC target links its
# runtimes as DLLs.
if(MINGW)
    add_link_options(-static)
endif()

# Function tracing, as in GUI.Forms' CMakeLists.txt: every C++ function of the
# package can be traced by the program that links it. The package's targets
# are traced after the last of them is defined, below, each with the trace
# runtime linked (../FunctionTrace.cmake); STXlib traces its own.
option(GUI_FORMS_FUNCTION_TRACE "Build the functions so that a run can trace them" ON)
include("${_stx_gui_cmake}/FunctionTrace.cmake")

# --- component `stx`: the stx root, without stx_skia and without tests -------
set(CMAKE_INSTALL_DEFAULT_COMPONENT_NAME stx)
set(STX_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(STX_WITH_SKIA OFF CACHE BOOL "" FORCE)
add_subdirectory("${GUI_FORMS_STX_SOURCE_DIR}" stx)

# --- component `build`: stx_skia ---------------------------------------------
set(CMAKE_INSTALL_DEFAULT_COMPONENT_NAME build)
set(STX_SKIA_TESTS OFF CACHE BOOL "" FORCE)
set(STX_SKIA_INSTALL ON CACHE BOOL "" FORCE)
if(GUI_FORMS_STX_PACKAGE_SKIA)
    set(STX_SKIA_SWIZZLE_ONLY OFF CACHE BOOL "" FORCE)
else()
    set(STX_SKIA_SWIZZLE_ONLY ON CACHE BOOL "" FORCE)
endif()
add_subdirectory("${GUI_FORMS_STX_SOURCE_DIR}/stx_skia" stx_skia)

# The package's targets, traced with the runtime linked, but STXlib's: the
# STXlib that stx fetches traces its libraries itself and never its state.
set(_stx_traced FALSE)
if(GUI_FORMS_FUNCTION_TRACE)
    get_target_property(_stx_stxlib_source stxlib_boundary SOURCE_DIR)
    gui_forms_trace_targets("${CMAKE_CURRENT_SOURCE_DIR}" EXCEPT_UNDER "${_stx_stxlib_source}" RESULT _stx_traced)
endif()
gui_forms_check_function_trace("${CMAKE_CURRENT_SOURCE_DIR}")

# Left out of the trace: files whose functions each handle a few bytes or one
# row and are called millions of times a run (counted over the Gallery's
# pages). Their time is their caller's.
if(_stx_traced)
    set_property(SOURCE "${GUI_FORMS_STX_SOURCE_DIR}/stx_zlib/src/inflate.cpp"
        "${GUI_FORMS_STX_SOURCE_DIR}/stx_zlib/src/checksum.cpp"
        TARGET_DIRECTORY stx_zlib APPEND PROPERTY COMPILE_OPTIONS -fno-stx-trace)
    if(TARGET stx_skia)
        set(_stx_skia_rows SkBlitter SkBlitter_ARGB32 SkBlitRow_D32 SkScan_AAAPath)
        list(TRANSFORM _stx_skia_rows PREPEND "${GUI_FORMS_STX_SOURCE_DIR}/stx_skia/skia/src/core/")
        list(TRANSFORM _stx_skia_rows APPEND .cpp)
        set_property(SOURCE ${_stx_skia_rows} TARGET_DIRECTORY stx_skia APPEND PROPERTY COMPILE_OPTIONS -fno-stx-trace)
    endif()
endif()

# The stx source's data the GUI.Forms build and its packages read: the
# markdown corpus, and every licence file packaging/licenses.json names under
# $STX, at its path in the stx source (gui_forms_devkit's package_programs.py and tools/package_notices.py read them there
# when no stx checkout is at hand).
install(DIRECTORY "${GUI_FORMS_STX_SOURCE_DIR}/stx_rtf2md/tests/corpus/"
    DESTINATION ${CMAKE_INSTALL_DATADIR}/stx_text/rtf2md_corpus)
set(_stx_notice_root ${CMAKE_INSTALL_DATADIR}/stx_text/notices)
install(FILES "${_stx_third_party}/unicode/LICENSE.txt" DESTINATION ${_stx_notice_root}/third_party/unicode)
install(FILES "${GUI_FORMS_STX_SOURCE_DIR}/stx_skia/LICENSE" "${GUI_FORMS_STX_SOURCE_DIR}/stx_skia/LICENSE-Skia"
    DESTINATION ${_stx_notice_root}/stx_skia)
install(FILES "${GUI_FORMS_STX_SOURCE_DIR}/stx_zlib/LICENSE" "${GUI_FORMS_STX_SOURCE_DIR}/stx_zlib/LICENSE-puff.txt"
    "${GUI_FORMS_STX_SOURCE_DIR}/stx_zlib/LICENSE-zlib.txt" DESTINATION ${_stx_notice_root}/stx_zlib)
install(FILES "${GUI_FORMS_STX_SOURCE_DIR}/stx_png/LICENSE" DESTINATION ${_stx_notice_root}/stx_png)
install(FILES "${GUI_FORMS_STX_SOURCE_DIR}/stx_raster3d/LICENSE" DESTINATION ${_stx_notice_root}/stx_raster3d)
install(FILES "${GUI_FORMS_STX_SOURCE_DIR}/stx_rtf2md/LICENSE" DESTINATION ${_stx_notice_root}/stx_rtf2md)
install(FILES "${GUI_FORMS_STX_SOURCE_DIR}/stx_fontpack/LICENSE" DESTINATION ${_stx_notice_root}/stx_fontpack)
install(FILES "${GUI_FORMS_STX_SOURCE_DIR}/stx_svg/LICENSE" "${GUI_FORMS_STX_SOURCE_DIR}/stx_svg/PROVENANCE.md"
    DESTINATION ${_stx_notice_root}/stx_svg)
install(FILES "${GUI_FORMS_STX_SOURCE_DIR}/stx_json/LICENSE" DESTINATION ${_stx_notice_root}/stx_json)
