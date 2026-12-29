# Everything GUI.Forms takes from malkuth-software/stx, consumed as one built
# package (cmake/stx_package/CMakeLists.txt): the stx libraries (stx_zlib,
# stx_png, stx_raster3d, stx_rtf2md and, for audio builds, stx_vorbis; owner ruling
# 2026-11-03, decision 3(a)), stx_skia, and the third-party sources of stx
# third_party/ (now only the Unicode data and its licence; owner, 2026-11-05:
# this repository carries no third-party sources). Markdown, bidi, line breaking, script runs and
# shaping are STXlib's since 2026-11-16 (stxlib::markdown,
# stxlib::textlayout, stxlib::glyphs; HarfBuzz is no longer built). This build
# compiles none of them: it links the package.
#
# Inputs:
# - stx.lock names the stx commit GUI.Forms builds with, in lockstep.
# - GUI_FORMS_STX_PREFIX=<dir> names a package already built (an SDK build, a
#   product's lockstep build): nothing is fetched or built, and the configure
#   stops unless the package was built from stx.lock's commit with the
#   renderer and audio choices of this configuration.
# - GUI_FORMS_STX_PACKAGE_DIR=<dir> (default <build>/stx-package) is where the
#   package is built, and reused while its stamp matches: the stx commit, this
#   file and the package recipe, and the compilers, build type, flags,
#   generator and choices passed to the recipe. CI restores it from a cache
#   keyed by the same inputs, so a matching package is linked without fetching
#   stx at all; a stamp that differs (or no package) fetches the stx source
#   and builds the package again at configure time.
# - FETCHCONTENT_SOURCE_DIR_GUI_FORMS_STX=<dir> replaces the pinned commit with
#   a local stx checkout (lockstep development); the package is then brought up
#   to date before every build, so edits there reach this build.
# - GUI_FORMS_ENABLE_SKIA and GUI_FORMS_BUILD_AUDIO (stx_vorbis, the Ogg
#   decoder) choose what the package holds; stxlib::audio is always in it.
#
# Outputs:
# - the imported targets stxlib::state (a static archive: one module per
#   program, owner decision 2026-11-15), stxlib::boundary and stxlib::algorithms
#   (STXlib at stx's stxlib.lock commit),
#   stx_zlib::stx_zlib, stx_png::stx_png, stx_raster3d::stx_raster3d,
#   stx_rtf2md::stx_rtf2md, stx_fontpack::stx_fontpack and stx_fontpack::tool
#   (the font pack's loader and packing tool), stx_svg::stx_svg and
#   stx_svg::pack_tool (the SVG reader and its pack tool), stx_json::stx_json
#   (the JSON reader and writer) (and stx_vorbis's when asked);
#   stx_skia::swizzle and, with the renderer, stx_skia::stx_skia;
# - GUI_FORMS_STX_PREFIX_DIR, the package's stx libraries (<package>/stx), which
#   the SDK install copies whole (GUIFormsConfig finds the packages beside
#   GUI.Forms);
# - GUI_FORMS_STX_BUILD_PREFIX_DIR, what only this build links
#   (<package>/build), with the markdown corpus
#   (share/stx_text/rtf2md_corpus) and the licences the SDK and the programs
#   ship (share/stx_text/notices, at their paths in the stx source);
# - GUI_FORMS_STX_SOURCE_DIR, the stx source when this configure fetched it (or
#   the local checkout), and empty when the package was reused: only the
#   fuzzers compile stx sources, and they fetch it always.
#
# A failed package build stops the configure and leaves no stamp.
include(FetchContent)
get_filename_component(_gui_stx_root "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
# The stamp's file digests ignore line endings (cmake/StxDigest.cmake).
include("${CMAKE_CURRENT_LIST_DIR}/StxDigest.cmake")
set(GUI_FORMS_STX_PREFIX "" CACHE PATH "A built stx package (cmake/stx_package) to link as is (empty: build or reuse GUI_FORMS_STX_PACKAGE_DIR)")
set(GUI_FORMS_STX_PACKAGE_DIR "${CMAKE_BINARY_DIR}/stx-package" CACHE PATH "Where the stx package is built and reused")
file(TO_CMAKE_PATH "${GUI_FORMS_STX_PREFIX}" _gui_stx_given_prefix)
file(TO_CMAKE_PATH "${GUI_FORMS_STX_PACKAGE_DIR}" _gui_stx_package_dir)

# The package's choices, recorded in its stamp and checked for a given prefix.
set(STX_SIMD_DEFAULT_PATH "autovectorized" CACHE STRING "Default SIMD implementation in STXlib and stx_skia")
set_property(CACHE STX_SIMD_DEFAULT_PATH PROPERTY STRINGS autovectorized intrinsics)
if(NOT STX_SIMD_DEFAULT_PATH MATCHES "^(autovectorized|intrinsics)$")
    message(FATAL_ERROR "STX_SIMD_DEFAULT_PATH must be autovectorized or intrinsics")
endif()
set(_gui_stx_with_vorbis OFF)
if(GUI_FORMS_BUILD_AUDIO)
    set(_gui_stx_with_vorbis ON)
endif()
set(_gui_stx_with_skia OFF)
if(GUI_FORMS_ENABLE_SKIA)
    set(_gui_stx_with_skia ON)
endif()
set(_gui_stx_choices "skia = ${_gui_stx_with_skia}\nvorbis = ${_gui_stx_with_vorbis}\nsimd_path = ${STX_SIMD_DEFAULT_PATH}\n")
# The high-integrity configuration's STXlib settings (cmake/HighIntegrity.cmake):
# a line of their own, only when on, so an ordinary package's stamp is unchanged.
if(GUI_FORMS_HIGH_INTEGRITY)
    string(REPLACE ";" " " _gui_stx_high_integrity "${GUI_FORMS_HIGH_INTEGRITY_STX_ARGUMENTS}")
    string(APPEND _gui_stx_choices "high_integrity = ${_gui_stx_high_integrity}\n")
endif()
if(GUI_FORMS_WEB_STATIC)
    string(REPLACE ";" " " _gui_stx_web_static "${GUI_FORMS_WEB_STATIC_STX_ARGUMENTS}")
    string(APPEND _gui_stx_choices "web_static = ${_gui_stx_web_static}\n")
endif()

# A moved pin configures again, so the package's stamp is compared and the
# package rebuilt; without this an existing tree kept the old stx.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_gui_stx_root}/stx.lock")
file(STRINGS "${_gui_stx_root}/stx.lock" _gui_stx_lock REGEX "^(repository|commit) = ")
set(_gui_stx_repository "")
set(_gui_stx_commit "")
foreach(_gui_stx_line IN LISTS _gui_stx_lock)
    if(_gui_stx_line MATCHES "^repository = \"([A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+)\"$")
        set(_gui_stx_repository "${CMAKE_MATCH_1}")
    elseif(_gui_stx_line MATCHES "^commit = \"([0-9a-f]+)\"$")
        set(_gui_stx_commit "${CMAKE_MATCH_1}")
    endif()
endforeach()
string(LENGTH "${_gui_stx_commit}" _gui_stx_commit_length)
if(_gui_stx_repository STREQUAL "" OR NOT _gui_stx_commit_length EQUAL 40)
    message(FATAL_ERROR "stx.lock needs repository = \"owner/name\" and a 40-character commit")
endif()

set(_gui_stx_overridden OFF)
if(DEFINED FETCHCONTENT_SOURCE_DIR_GUI_FORMS_STX AND NOT FETCHCONTENT_SOURCE_DIR_GUI_FORMS_STX STREQUAL "")
    set(_gui_stx_overridden ON)
endif()
set(_gui_stx_stamp_name "gui-forms-stx-package.stamp")
set(GUI_FORMS_STX_SOURCE_DIR "")

# Fetches the stx source at stx.lock's commit (or takes the local checkout)
# into GUI_FORMS_STX_SOURCE_DIR; nothing is built here.
# The last lines of a log (at most 60), so a CI job that cannot keep the
# file still shows why the stx package failed.
function(_gui_stx_log_tail log out)
    set(tail "")
    if(EXISTS "${log}")
        file(STRINGS "${log}" lines)
        list(LENGTH lines count)
        set(first 0)
        if(count GREATER 60)
            math(EXPR first "${count} - 60")
        endif()
        if(count GREATER 0)
            math(EXPR last "${count} - 1")
            foreach(index RANGE ${first} ${last})
                list(GET lines ${index} line)
                string(APPEND tail "  ${line}\n")
            endforeach()
        endif()
    endif()
    set(${out} "${tail}" PARENT_SCOPE)
endfunction()

macro(_gui_stx_fetch_source)
    FetchContent_Declare(gui_forms_stx
        GIT_REPOSITORY https://github.com/${_gui_stx_repository}.git
        GIT_TAG ${_gui_stx_commit}
        GIT_CONFIG core.autocrlf=false
        SOURCE_SUBDIR gui-forms-no-upstream-build)
    FetchContent_MakeAvailable(gui_forms_stx)
    set(GUI_FORMS_STX_SOURCE_DIR "${gui_forms_stx_SOURCE_DIR}")
    if(NOT EXISTS "${GUI_FORMS_STX_SOURCE_DIR}/stx_zlib/CMakeLists.txt" OR
       NOT EXISTS "${GUI_FORMS_STX_SOURCE_DIR}/stx_skia/CMakeLists.txt")
        message(FATAL_ERROR "the stx source at ${GUI_FORMS_STX_SOURCE_DIR} is not an stx checkout with stx_skia/ "
                            "and third_party/ (stx.lock must name a commit after the move of 2026-11-08)")
    endif()
endmacro()

if(NOT _gui_stx_given_prefix STREQUAL "")
    # A package built elsewhere: read its stamp's record, never rebuild it.
    set(_gui_stx_package "${_gui_stx_given_prefix}")
    if(NOT EXISTS "${_gui_stx_package}/${_gui_stx_stamp_name}")
        message(FATAL_ERROR "GUI_FORMS_STX_PREFIX=${_gui_stx_package} is not a built stx package (no "
                            "${_gui_stx_stamp_name}); configure once without it and pass that build's "
                            "GUI_FORMS_STX_PACKAGE_DIR (default <build>/stx-package)")
    endif()
    file(READ "${_gui_stx_package}/${_gui_stx_stamp_name}" _gui_stx_recorded)
    string(FIND "${_gui_stx_recorded}" "commit = ${_gui_stx_commit}\n${_gui_stx_choices}" _gui_stx_record_at)
    if(NOT _gui_stx_record_at EQUAL 0)
        message(FATAL_ERROR "the stx package at ${_gui_stx_package} was built as\n${_gui_stx_recorded}"
                            "but this configuration needs\ncommit = ${_gui_stx_commit} (stx.lock)\n${_gui_stx_choices}")
    endif()
    message(STATUS "stx: linking the package at ${_gui_stx_package}")
else()
    set(_gui_stx_package "${_gui_stx_package_dir}")
    set(_gui_stx_build "${CMAKE_BINARY_DIR}/stx-package-build")
    set(_gui_stx_recipe "${_gui_stx_root}/cmake/stx_package")
    # The settings the package is built with; each is passed only when this
    # build sets it. The build type's own flags are included, so a sanitized
    # build's debug information reaches the package as it did when these
    # sources were part of this build.
    string(TOUPPER "${CMAKE_BUILD_TYPE}" _gui_stx_build_type)
    set(_gui_stx_arguments
        -DGUI_FORMS_STX_PACKAGE_SKIA=${_gui_stx_with_skia}
        -DSTX_SIMD_DEFAULT_PATH=${STX_SIMD_DEFAULT_PATH}
        -DSTX_WITH_VORBIS=${_gui_stx_with_vorbis}
        -DGUI_FORMS_FUNCTION_TRACE=${GUI_FORMS_FUNCTION_TRACE}
        # One module (owner decision, 2026-11-15): STXlib's state is a static
        # archive linked into the one module that holds it, a program or the C
        # ABI library, whose shared object needs position-independent code.
        -DSTXLIB_STATE_SHARED=OFF
        ${GUI_FORMS_HIGH_INTEGRITY_STX_ARGUMENTS}
        # The static web build's single thread and fixed block (cmake/WebStatic.cmake).
        ${GUI_FORMS_WEB_STATIC_STX_ARGUMENTS}
        # A guest build's STXlib state is private to its module (cmake/Guest.cmake).
        ${GUI_FORMS_GUEST_STX_ARGUMENTS}
        -DCMAKE_POSITION_INDEPENDENT_CODE=ON
        "-DCMAKE_C_COMPILER=${CMAKE_C_COMPILER}"
        "-DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}")
    # A local STXlib checkout for stx's own STXlib fetch (stx cmake/Stxlib.cmake,
    # FETCHCONTENT_SOURCE_DIR_STXLIB), for lockstep STXlib work; recorded in
    # the stamp by its path like the other settings.
    if(DEFINED FETCHCONTENT_SOURCE_DIR_STXLIB AND NOT FETCHCONTENT_SOURCE_DIR_STXLIB STREQUAL "")
        list(APPEND _gui_stx_arguments "-DFETCHCONTENT_SOURCE_DIR_STXLIB=${FETCHCONTENT_SOURCE_DIR_STXLIB}")
    endif()
    set(_gui_stx_settings CMAKE_BUILD_TYPE CMAKE_TOOLCHAIN_FILE CMAKE_MAKE_PROGRAM
        CMAKE_C_FLAGS CMAKE_CXX_FLAGS CMAKE_EXE_LINKER_FLAGS CMAKE_POSITION_INDEPENDENT_CODE
        CMAKE_INSTALL_LIBDIR CMAKE_OSX_ARCHITECTURES CMAKE_OSX_DEPLOYMENT_TARGET CMAKE_OSX_SYSROOT
        CMAKE_MSVC_RUNTIME_LIBRARY)
    if(NOT _gui_stx_build_type STREQUAL "")
        list(APPEND _gui_stx_settings CMAKE_C_FLAGS_${_gui_stx_build_type} CMAKE_CXX_FLAGS_${_gui_stx_build_type})
    endif()
    # The MSVC target's C++ library and runtime choices
    # (cmake/llvm-windows-msvc.cmake), so that anything the package links
    # links the same startup objects and exception runtime as this build.
    if(GUI_FORMS_WINDOWS_MSVC_TARGET)
        list(APPEND _gui_stx_settings GUI_FORMS_LIBCXX_PREFIX GUI_FORMS_MSVC_VCRUNTIME GUI_FORMS_MSVC_STARTUP
            GUI_FORMS_MSVC_STARTUP_PREFIX GUI_FORMS_MSVC_EH_RUNTIME
            GUI_FORMS_MSVC_RUNTIME GUI_FORMS_OWN_RUNTIME_SOURCE GUI_FORMS_OWN_RUNTIME_PREFIX GUI_FORMS_LINK_MAP)
        if(NOT GUI_FORMS_MSVC_EH_RUNTIME_LIBRARIES STREQUAL "")
            string(REPLACE ";" "\;" _gui_stx_eh_libraries "${GUI_FORMS_MSVC_EH_RUNTIME_LIBRARIES}")
            list(APPEND _gui_stx_arguments "-DGUI_FORMS_MSVC_EH_RUNTIME_LIBRARIES=${_gui_stx_eh_libraries}")
        endif()
    endif()
    # The stamp names the toolchain file by its content, not its path: the
    # native and programs jobs spell the same file differently on Windows.
    set(_gui_stx_stamped_arguments ${_gui_stx_arguments})
    foreach(_gui_stx_setting IN LISTS _gui_stx_settings)
        if(DEFINED ${_gui_stx_setting} AND NOT "${${_gui_stx_setting}}" STREQUAL "")
            list(APPEND _gui_stx_arguments "-D${_gui_stx_setting}=${${_gui_stx_setting}}")
            if(_gui_stx_setting STREQUAL "CMAKE_TOOLCHAIN_FILE")
                gui_forms_text_digest("${CMAKE_TOOLCHAIN_FILE}" _gui_stx_toolchain_digest)
                list(APPEND _gui_stx_stamped_arguments "toolchain=${_gui_stx_toolchain_digest}")
            else()
                list(APPEND _gui_stx_stamped_arguments "-D${_gui_stx_setting}=${${_gui_stx_setting}}")
            endif()
        endif()
    endforeach()
    # The compiler launchers (ccache) change no object, so they are passed but
    # left out of the stamp.
    set(_gui_stx_launchers "")
    foreach(_gui_stx_setting IN ITEMS CMAKE_C_COMPILER_LAUNCHER CMAKE_CXX_COMPILER_LAUNCHER)
        if(DEFINED ${_gui_stx_setting} AND NOT "${${_gui_stx_setting}}" STREQUAL "")
            list(APPEND _gui_stx_launchers "-D${_gui_stx_setting}=${${_gui_stx_setting}}")
        endif()
    endforeach()
    gui_forms_text_digest("${CMAKE_CURRENT_LIST_FILE}" _gui_stx_this_digest)
    gui_forms_text_digest("${_gui_stx_recipe}/CMakeLists.txt" _gui_stx_recipe_digest)
    string(SHA256 _gui_stx_inputs "${_gui_stx_this_digest};${_gui_stx_recipe_digest};${CMAKE_GENERATOR};${_gui_stx_stamped_arguments}")
    set(_gui_stx_stamp "commit = ${_gui_stx_commit}\n${_gui_stx_choices}inputs = ${_gui_stx_inputs}\n")
    set(_gui_stx_recorded "")
    if(EXISTS "${_gui_stx_package}/${_gui_stx_stamp_name}")
        file(READ "${_gui_stx_package}/${_gui_stx_stamp_name}" _gui_stx_recorded)
    endif()
    # A package dir another live build tree built (its GUI_FORMS_STX_PACKAGE_DIR
    # pointed here too) is never rebuilt with this tree's choices: two trees
    # with different options would take turns replacing each other's package
    # (2026-11-10: a sanitized tree, Skia and audio off, rebuilt the
    # integrator's package in place, and every tree linking it lost
    # libstx_skia.a). Give this tree its own GUI_FORMS_STX_PACKAGE_DIR, or link
    # the other one read-only with GUI_FORMS_STX_PREFIX.
    set(_gui_stx_owner_name "gui-forms-stx-package.owner")
    set(_gui_stx_owner "")
    if(EXISTS "${_gui_stx_package}/${_gui_stx_owner_name}")
        file(READ "${_gui_stx_package}/${_gui_stx_owner_name}" _gui_stx_owner)
        string(STRIP "${_gui_stx_owner}" _gui_stx_owner)
    endif()
    # The same tree reached through a symbolic link (a build directory moved
    # to another volume and linked back) is still this tree: the owner and
    # this tree are compared by their real paths.
    set(_gui_stx_owner_real "")
    if(NOT _gui_stx_owner STREQUAL "" AND EXISTS "${_gui_stx_owner}")
        file(REAL_PATH "${_gui_stx_owner}" _gui_stx_owner_real)
    endif()
    file(REAL_PATH "${CMAKE_BINARY_DIR}" _gui_stx_binary_real)
    if(NOT _gui_stx_recorded STREQUAL _gui_stx_stamp AND NOT _gui_stx_recorded STREQUAL "" AND
       NOT _gui_stx_owner STREQUAL "" AND NOT _gui_stx_owner_real STREQUAL _gui_stx_binary_real AND
       EXISTS "${_gui_stx_owner}/CMakeCache.txt")
        message(FATAL_ERROR "the stx package at ${_gui_stx_package} belongs to the build tree ${_gui_stx_owner}, "
                            "which built it as
${_gui_stx_recorded}but this configuration needs
${_gui_stx_stamp}"
                            "Rebuilding it here would replace that tree's package. Give this build its own "
                            "GUI_FORMS_STX_PACKAGE_DIR, or link that package as is with GUI_FORMS_STX_PREFIX "
                            "(only when the choices match).")
    endif()
    if(_gui_stx_overridden OR NOT _gui_stx_recorded STREQUAL _gui_stx_stamp)
        _gui_stx_fetch_source()
        file(REMOVE "${_gui_stx_package}/${_gui_stx_stamp_name}")
        message(STATUS "stx: building the package from ${GUI_FORMS_STX_SOURCE_DIR} into ${_gui_stx_package}")
        # The package's tree is kept: before its configure the cache and the
        # detected compiler and system go, so it reads its options as a fresh
        # tree does; after it, Ninja removes what the new graph no longer makes
        # (tools/toolkit_configure.py, configure_kept).
        file(REMOVE "${_gui_stx_build}/CMakeCache.txt")
        file(GLOB _gui_stx_detected "${_gui_stx_build}/CMakeFiles/*/CMakeSystem.cmake")
        foreach(_gui_stx_system IN LISTS _gui_stx_detected)
            get_filename_component(_gui_stx_system_dir "${_gui_stx_system}" DIRECTORY)
            file(REMOVE_RECURSE "${_gui_stx_system_dir}")
        endforeach()
        execute_process(
            COMMAND "${CMAKE_COMMAND}" -S "${_gui_stx_recipe}" -B "${_gui_stx_build}" -G "${CMAKE_GENERATOR}"
                    "-DGUI_FORMS_STX_SOURCE_DIR=${GUI_FORMS_STX_SOURCE_DIR}" ${_gui_stx_arguments} ${_gui_stx_launchers}
            RESULT_VARIABLE _gui_stx_result OUTPUT_FILE "${CMAKE_BINARY_DIR}/stx-configure.log"
            ERROR_FILE "${CMAKE_BINARY_DIR}/stx-configure.log")
        if(NOT _gui_stx_result EQUAL 0)
            _gui_stx_log_tail("${CMAKE_BINARY_DIR}/stx-configure.log" _gui_stx_tail)
            message(FATAL_ERROR "stx: package configure failed (${CMAKE_BINARY_DIR}/stx-configure.log); its last lines:\n${_gui_stx_tail}")
        endif()
        if(CMAKE_GENERATOR STREQUAL "Ninja")
            execute_process(
                COMMAND "${CMAKE_MAKE_PROGRAM}" -C "${_gui_stx_build}" -t cleandead
                RESULT_VARIABLE _gui_stx_result OUTPUT_QUIET ERROR_FILE "${CMAKE_BINARY_DIR}/stx-configure.log")
            if(NOT _gui_stx_result EQUAL 0)
                message(FATAL_ERROR "stx: ninja -t cleandead failed in ${_gui_stx_build} (${CMAKE_BINARY_DIR}/stx-configure.log)")
            endif()
        endif()
        execute_process(
            COMMAND "${CMAKE_COMMAND}" --build "${_gui_stx_build}"
            RESULT_VARIABLE _gui_stx_result OUTPUT_FILE "${CMAKE_BINARY_DIR}/stx-build.log"
            ERROR_FILE "${CMAKE_BINARY_DIR}/stx-build.log")
        if(NOT _gui_stx_result EQUAL 0)
            _gui_stx_log_tail("${CMAKE_BINARY_DIR}/stx-build.log" _gui_stx_tail)
            message(FATAL_ERROR "stx: package build failed (${CMAKE_BINARY_DIR}/stx-build.log); its last lines:\n${_gui_stx_tail}")
        endif()
        # Each component into a prefix of its own, emptied first, so nothing
        # of an earlier package remains.
        file(REMOVE_RECURSE "${_gui_stx_package}/stx" "${_gui_stx_package}/build")
        foreach(_gui_stx_component IN ITEMS stx build)
            execute_process(
                COMMAND "${CMAKE_COMMAND}" --install "${_gui_stx_build}" --component ${_gui_stx_component}
                        --prefix "${_gui_stx_package}/${_gui_stx_component}"
                RESULT_VARIABLE _gui_stx_result OUTPUT_FILE "${CMAKE_BINARY_DIR}/stx-install.log"
                ERROR_FILE "${CMAKE_BINARY_DIR}/stx-install.log")
            if(NOT _gui_stx_result EQUAL 0)
                message(FATAL_ERROR "stx: package install failed (${CMAKE_BINARY_DIR}/stx-install.log)")
            endif()
        endforeach()
        file(WRITE "${_gui_stx_package}/${_gui_stx_stamp_name}" "${_gui_stx_stamp}")
        file(WRITE "${_gui_stx_package}/${_gui_stx_owner_name}" "${CMAKE_BINARY_DIR}
")
        # tools/ci_build.py reports whether this configure built the package.
        file(WRITE "${CMAKE_BINARY_DIR}/stx-package-built.txt" "${_gui_stx_package}\n")
    else()
        file(REMOVE "${CMAKE_BINARY_DIR}/stx-package-built.txt")
        message(STATUS "stx: reusing the package at ${_gui_stx_package}")
    endif()
    if(_gui_stx_overridden)
        # A local checkout changes between configures: every build first brings
        # the package up to date (gui_forms_core depends on this target), and
        # the imported archives' new timestamps relink what uses them.
        add_custom_target(gui_forms_stx_refresh
            COMMAND "${CMAKE_COMMAND}" --build "${_gui_stx_build}"
            COMMAND "${CMAKE_COMMAND}" --install "${_gui_stx_build}" --component stx --prefix "${_gui_stx_package}/stx"
            COMMAND "${CMAKE_COMMAND}" --install "${_gui_stx_build}" --component build --prefix "${_gui_stx_package}/build"
            COMMENT "stx: refreshing ${_gui_stx_package} from ${GUI_FORMS_STX_SOURCE_DIR}"
            VERBATIM)
    endif()
endif()

# The package root this configure links, which nested generations of this
# source (cmake/ApplicationText.cmake's consumer checks) link as their prefix.
set(GUI_FORMS_STX_PACKAGE_ROOT "${_gui_stx_package}")
set(GUI_FORMS_STX_PREFIX_DIR "${_gui_stx_package}/stx")
set(GUI_FORMS_STX_BUILD_PREFIX_DIR "${_gui_stx_package}/build")
list(PREPEND CMAKE_PREFIX_PATH "${GUI_FORMS_STX_PREFIX_DIR}" "${GUI_FORMS_STX_BUILD_PREFIX_DIR}")
# find_package takes a cached <name>_DIR before any PATHS, so a tree that
# once linked another package (a renamed GUI_FORMS_STX_PACKAGE_DIR, or a
# GUI_FORMS_STX_PREFIX since emptied) would keep linking that package's
# libraries and config: cp37's M4 tree built against stx-package-preview's
# STXlib, without stxlib::mcp, while it built and stamped stx-package-cp37.
# A cached directory outside this package is dropped and found again here.
foreach(_gui_stx_found stxlib stx_zlib stx_png stx_raster3d stx_rtf2md stx_fontpack stx_svg stx_json stx_vorbis stx_skia)
    if(DEFINED CACHE{${_gui_stx_found}_DIR})
        file(TO_CMAKE_PATH "${${_gui_stx_found}_DIR}" _gui_stx_found_dir)
        string(FIND "${_gui_stx_found_dir}/" "${_gui_stx_package}/" _gui_stx_found_at)
        if(NOT _gui_stx_found_at EQUAL 0)
            unset(${_gui_stx_found}_DIR CACHE)
        endif()
    endif()
endforeach()
# The packages' imported targets are global: a consumer that adds GUI.Forms
# with add_subdirectory names stxlib::boundary and stxlib::state from its own
# directory (gui_forms_use_library_allocator links them into its program), and
# an imported target is otherwise visible only here and below
# (tools/subdirectory_consumer).
set(_gui_stx_targets_global "${CMAKE_FIND_PACKAGE_TARGETS_GLOBAL}")
set(CMAKE_FIND_PACKAGE_TARGETS_GLOBAL ON)
# STXlib, which stx builds at its stxlib.lock commit and installs beside its
# packages: the CONV surface (stxlib::conv), the SIMD level and the controls'
# row height index.
find_package(stxlib CONFIG REQUIRED NO_DEFAULT_PATH PATHS "${GUI_FORMS_STX_PREFIX_DIR}")
# stxlib::state is a static archive (STXLIB_STATE_SHARED OFF above): each
# module, a program or the C ABI library, holds the one allocator, identity
# issuer and SIMD selection, which the engine's STXlib code and the module's
# own reach alike. A package built with a shared state (an older stamp, or one
# given read-only through GUI_FORMS_STX_PREFIX) would put a second module in
# every program, so it is refused.
get_target_property(_gui_stxlib_state_type stxlib::state TYPE)
if(NOT _gui_stxlib_state_type STREQUAL "STATIC_LIBRARY")
    message(FATAL_ERROR "the stx package at ${_gui_stx_package} has a shared stxlib_state; GUI.Forms links "
                        "STXlib's state statically into each module (stx's cmake/Stxlib.cmake: "
                        "STXLIB_STATE_SHARED OFF; cmake/Stx.cmake passes it when it builds the package)")
endif()
gui_forms_guest_check_stxlib_state()
find_package(stx_zlib CONFIG REQUIRED NO_DEFAULT_PATH PATHS "${GUI_FORMS_STX_PREFIX_DIR}")
find_package(stx_png CONFIG REQUIRED NO_DEFAULT_PATH PATHS "${GUI_FORMS_STX_PREFIX_DIR}")
find_package(stx_raster3d CONFIG REQUIRED NO_DEFAULT_PATH PATHS "${GUI_FORMS_STX_PREFIX_DIR}")
find_package(stx_rtf2md CONFIG REQUIRED NO_DEFAULT_PATH PATHS "${GUI_FORMS_STX_PREFIX_DIR}")
find_package(stx_fontpack CONFIG REQUIRED NO_DEFAULT_PATH PATHS "${GUI_FORMS_STX_PREFIX_DIR}")
find_package(stx_svg CONFIG REQUIRED NO_DEFAULT_PATH PATHS "${GUI_FORMS_STX_PREFIX_DIR}")
find_package(stx_json CONFIG REQUIRED NO_DEFAULT_PATH PATHS "${GUI_FORMS_STX_PREFIX_DIR}")
if(_gui_stx_with_vorbis)
    find_package(stx_vorbis CONFIG REQUIRED NO_DEFAULT_PATH PATHS "${GUI_FORMS_STX_PREFIX_DIR}")
endif()
find_package(stx_skia CONFIG REQUIRED NO_DEFAULT_PATH PATHS "${GUI_FORMS_STX_BUILD_PREFIX_DIR}")
set(CMAKE_FIND_PACKAGE_TARGETS_GLOBAL "${_gui_stx_targets_global}")
