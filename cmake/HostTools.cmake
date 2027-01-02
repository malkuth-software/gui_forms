# The build-time tools a build runs (code generators and checks), and where
# they come from: one mechanism for every tool.
#
# A native build runs the tools it compiles. A cross build (CMAKE_CROSSCOMPILING,
# for example Windows x64 configured on a Mac through tools/own_runtime.py's
# wrapper) cannot run them: it takes each from GUI_FORMS_HOST_TOOLS_DIR, the
# root of a native build of the same commit (or an install prefix of one; a
# list of such folders is searched in order), as an IMPORTED executable.
# Given in a native build, GUI_FORMS_HOST_TOOLS_DIR is used the same way. A
# tool a build needs and the folders lack stops the configure, naming it; no
# generator is ever skipped.
#
# The SDK installs this file and GUIFormsConfig.cmake includes it, so a
# consumer (gui_forms_devkit, gui_forms_tests through the test cache) gets
# the same mechanism: GUI.Forms' tools resolve through it, and a consumer
# registers its own with gui_forms_add_host_tool() and writes its own
# <build>/gui_forms_host_tools.cmake with gui_forms_write_host_tools().
#
# The tools (file name on the host, the target a native build compiles):
#   gui_forms_stock_icon_generator  gui_forms_stock_icon_generator (stock icon records)
#   stx_fontpack_tool               stx_fontpack::tool (the font pack and its embedding)
#   gui_forms_form_compiler         GUIForms::form_compiler (gui_forms_add_form, _add_control, _add_form_schema)
#   gui_forms_form_compiler_lab     gui_forms_form_compiler_lab (the Gallery's page documents)
#   gui_forms_theme_check           GUIForms::theme_check (gui_forms_add_theme_check)
#   gui_forms_icon_tool             GUIForms::icon_tool (gui_forms_application_identity)
#   gui_forms_helpbook_compiler     GUIForms::helpbook_compiler (gui_forms_embed_helpbook)
#   gui_forms_lamp_keys             gui_forms_lamp_keys (gui_forms_light_planes, outside ALL; optional)
#   stx_svg_pack                    stx_svg::pack_tool (an SVG's pack, stx_svg's)
# The ones marked `sdk` are the tools an application's configure runs: the
# SDK installs them in bin/, built for the SDK's own platform, and its
# install checks that they are there (cmake/CheckSdkTools.cmake).
# Their outputs do not depend on the target: the stock icon records and the
# generated headers are text, and the font pack's format is little-endian
# throughout (stx_fontpack src/detail/base.hpp), so a host of either byte
# order or pointer size writes the same bytes. The host build must be of the
# same commit with the same control set (the form compilers link
# gui_forms_controls, whose schema the headers follow).
#
# Where a tool is found in GUI_FORMS_HOST_TOOLS_DIR: the paths a native build
# records in <build>/gui_forms_host_tools.cmake (written below, at the end of
# every native configure), else by file name in <dir>, <dir>/bin and
# <dir>/stx-package/stx/bin (the stx package's install, cmake/Stx.cmake).
#
# Sets GUI_FORMS_USE_HOST_TOOLS. Defines gui_forms_host_tool_for(), which
# cmake/GUIFormsForms.cmake and cmake/GUIFormsThemes.cmake call when it
# exists, and gui_forms_write_host_tools().
include_guard(GLOBAL)

set(GUI_FORMS_HOST_TOOLS_DIR "" CACHE STRING
    "Native builds (or installs) of this commit whose build-time tools a cross build runs, a list (cmake/HostTools.cmake)")
if(CMAKE_CROSSCOMPILING OR GUI_FORMS_HOST_TOOLS_DIR)
    set(GUI_FORMS_USE_HOST_TOOLS ON)
else()
    set(GUI_FORMS_USE_HOST_TOOLS OFF)
endif()
# The state lives in global properties, so a function called from any
# directory (or after a second find_package, which this guard skips) reads
# the same.
set_property(GLOBAL PROPERTY GUI_FORMS_USE_HOST_TOOLS ${GUI_FORMS_USE_HOST_TOOLS})

# Each tool a build can run: the target names that stand for it (separated
# by commas), then the host file name, then its marks (separated by commas):
# `optional` for a tool that gui_forms_host_tools does not build, `sdk` for
# one an application's configure runs, which the SDK installs. The one list:
# the host tools, the SDK's bin/ and its check all read it.
set(_GUI_FORMS_HOST_TOOLS
    "gui_forms_stock_icon_generator|gui_forms_stock_icon_generator"
    "stx_fontpack::tool|stx_fontpack_tool|sdk"
    "GUIForms::form_compiler,gui_forms_form_compiler|gui_forms_form_compiler|sdk"
    "gui_forms_form_compiler_lab,GUIForms::form_compiler_lab|gui_forms_form_compiler_lab|sdk"
    "GUIForms::theme_check,gui_forms_theme_check|gui_forms_theme_check|sdk"
    "GUIForms::icon_tool,gui_forms_icon_tool|gui_forms_icon_tool|sdk"
    "GUIForms::helpbook_compiler,gui_forms_helpbook_compiler|gui_forms_helpbook_compiler|sdk"
    "stx_svg::pack_tool|stx_svg_pack|sdk"
    "gui_forms_lamp_keys|gui_forms_lamp_keys|optional")
set_property(GLOBAL APPEND PROPERTY GUI_FORMS_HOST_TOOLS ${_GUI_FORMS_HOST_TOOLS})

# Registers a consumer's own build-time tool: `file` is its file name on the
# host, the rest the target names that stand for it.
function(gui_forms_add_host_tool file)
    if(NOT ARGN)
        message(FATAL_ERROR "gui_forms_add_host_tool: name the targets that stand for ${file}")
    endif()
    string(JOIN "," targets ${ARGN})
    set_property(GLOBAL APPEND PROPERTY GUI_FORMS_HOST_TOOLS "${targets}|${file}")
endfunction()

# Sets `variable` to the target a build runs for `tool` (a target name a
# native build compiles, as gui_forms_add_form's COMPILER or COMMAND names
# it): without host tools, `tool` itself; with them, the IMPORTED executable
# GUIFormsHost::<file name>, made on first use from GUI_FORMS_HOST_TOOLS_DIR.
# A tool no one registered is returned as given. OPTIONAL leaves `variable`
# empty when the host tool is missing instead of failing.
function(gui_forms_host_tool_for variable tool)
    cmake_parse_arguments(PARSE_ARGV 2 _gf "OPTIONAL" "" "")
    set(${variable} "${tool}" PARENT_SCOPE)
    get_property(_gf_use GLOBAL PROPERTY GUI_FORMS_USE_HOST_TOOLS)
    if(NOT _gf_use)
        return()
    endif()
    get_property(_gf_table GLOBAL PROPERTY GUI_FORMS_HOST_TOOLS)
    set(_gf_name "")
    foreach(_gf_entry IN LISTS _gf_table)
        string(REPLACE "|" ";" _gf_pair "${_gf_entry}")
        list(GET _gf_pair 0 _gf_targets)
        list(GET _gf_pair 1 _gf_file)
        string(REPLACE "," ";" _gf_targets "${_gf_targets}")
        if(tool IN_LIST _gf_targets OR tool STREQUAL "GUIFormsHost::${_gf_file}")
            set(_gf_name "${_gf_file}")
            break()
        endif()
    endforeach()
    if(NOT _gf_name)
        return()
    endif()
    set(_gf_imported "GUIFormsHost::${_gf_name}")
    if(NOT TARGET "${_gf_imported}")
        if(NOT GUI_FORMS_HOST_TOOLS_DIR)
            if(_gf_OPTIONAL)
                set(${variable} "" PARENT_SCOPE)
                return()
            endif()
            message(FATAL_ERROR "This build runs ${_gf_name} (for ${tool}) at build time and cannot run the one it "
                                "compiles (a cross build): set GUI_FORMS_HOST_TOOLS_DIR to a native build of the "
                                "same commit (cmake/HostTools.cmake)")
        endif()
        set(_gf_path "")
        set(_gf_searched "")
        foreach(_gf_given IN LISTS GUI_FORMS_HOST_TOOLS_DIR)
            file(TO_CMAKE_PATH "${_gf_given}" _gf_dir)
            list(APPEND _gf_searched "${_gf_dir}")
            if(NOT IS_DIRECTORY "${_gf_dir}")
                message(FATAL_ERROR "GUI_FORMS_HOST_TOOLS_DIR names ${_gf_dir}, which is not a directory")
            endif()
            # A native build's record of its tools (gui_forms_write_host_tools).
            unset(GUI_FORMS_HOST_TOOL_${_gf_name})
            if(EXISTS "${_gf_dir}/gui_forms_host_tools.cmake")
                include("${_gf_dir}/gui_forms_host_tools.cmake")
                set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_gf_dir}/gui_forms_host_tools.cmake")
            endif()
            if(GUI_FORMS_HOST_TOOL_${_gf_name} AND EXISTS "${GUI_FORMS_HOST_TOOL_${_gf_name}}")
                set(_gf_path "${GUI_FORMS_HOST_TOOL_${_gf_name}}")
                break()
            endif()
            find_program(_gf_found NAMES "${_gf_name}" PATHS "${_gf_dir}" "${_gf_dir}/bin" "${_gf_dir}/stx-package/stx/bin"
                         NO_DEFAULT_PATH NO_CACHE)
            if(_gf_found)
                set(_gf_path "${_gf_found}")
                break()
            endif()
        endforeach()
        if(NOT _gf_path)
            if(_gf_OPTIONAL)
                set(${variable} "" PARENT_SCOPE)
                return()
            endif()
            message(FATAL_ERROR "This build runs ${_gf_name} (for ${tool}) at build time and cannot run the one it "
                                "compiles (a cross build), but GUI_FORMS_HOST_TOOLS_DIR (${_gf_searched}) has none: "
                                "build that tool in a native build of this commit and point "
                                "GUI_FORMS_HOST_TOOLS_DIR at its root (cmake/HostTools.cmake)")
        endif()
        add_executable("${_gf_imported}" IMPORTED GLOBAL)
        set_target_properties("${_gf_imported}" PROPERTIES IMPORTED_LOCATION "${_gf_path}")
        message(STATUS "GUI.Forms host tool ${_gf_name}: ${_gf_path}")
    endif()
    set(${variable} "${_gf_imported}" PARENT_SCOPE)
endfunction()

# A native build records where its tools are, for a cross build's
# GUI_FORMS_HOST_TOOLS_DIR: <build>/gui_forms_host_tools.cmake, written at
# generation, with every registered tool that is a target here (built, or
# imported from an SDK). Called once at the end of a top-level CMakeLists.txt;
# a build that runs host tools itself writes nothing.
function(gui_forms_write_host_tools)
    get_property(_gf_use GLOBAL PROPERTY GUI_FORMS_USE_HOST_TOOLS)
    if(_gf_use)
        return()
    endif()
    get_property(_gf_table GLOBAL PROPERTY GUI_FORMS_HOST_TOOLS)
    list(REMOVE_DUPLICATES _gf_table)
    # gui_forms_host_tools builds every registered tool this build compiles
    # but the optional ones, so a host-tools build (tools/web_ci.sh
    # host-tools) follows this table instead of a list of its own.
    set(_gf_built "")
    foreach(_gf_entry IN LISTS _gf_table)
        string(REPLACE "|" ";" _gf_pair "${_gf_entry}")
        list(GET _gf_pair 0 _gf_targets)
        list(LENGTH _gf_pair _gf_fields)
        if(_gf_fields GREATER 2)
            list(GET _gf_pair 2 _gf_marks)
            string(REPLACE "," ";" _gf_marks "${_gf_marks}")
            if("optional" IN_LIST _gf_marks)
                continue()
            endif()
        endif()
        string(REPLACE "," ";" _gf_targets "${_gf_targets}")
        foreach(_gf_target IN LISTS _gf_targets)
            if(TARGET "${_gf_target}")
                get_target_property(_gf_real "${_gf_target}" ALIASED_TARGET)
                if(NOT _gf_real)
                    set(_gf_real "${_gf_target}")
                endif()
                get_target_property(_gf_imported "${_gf_real}" IMPORTED)
                if(NOT _gf_imported)
                    list(APPEND _gf_built "${_gf_real}")
                endif()
                break()
            endif()
        endforeach()
    endforeach()
    if(NOT TARGET gui_forms_host_tools)
        add_custom_target(gui_forms_host_tools)
        if(_gf_built)
            add_dependencies(gui_forms_host_tools ${_gf_built})
        endif()
    endif()
    set(_gf_text "# Generated by cmake/HostTools.cmake: this native build's build-time tools.\n")
    foreach(_gf_entry IN LISTS _gf_table)
        string(REPLACE "|" ";" _gf_pair "${_gf_entry}")
        list(GET _gf_pair 0 _gf_targets)
        list(GET _gf_pair 1 _gf_file)
        string(REPLACE "," ";" _gf_targets "${_gf_targets}")
        foreach(_gf_target IN LISTS _gf_targets)
            if(TARGET "${_gf_target}")
                string(APPEND _gf_text "set(GUI_FORMS_HOST_TOOL_${_gf_file} [==[$<TARGET_FILE:${_gf_target}>]==])\n")
                break()
            endif()
        endforeach()
    endforeach()
    # A multi-configuration generator writes one file a configuration (the
    # paths differ); a cross build then finds the tools by name.
    get_property(_gf_multi GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
    if(_gf_multi)
        set(_gf_output "${CMAKE_CURRENT_BINARY_DIR}/gui_forms_host_tools-$<CONFIG>.cmake")
    else()
        set(_gf_output "${CMAKE_CURRENT_BINARY_DIR}/gui_forms_host_tools.cmake")
    endif()
    file(GENERATE OUTPUT "${_gf_output}" CONTENT "${_gf_text}")
endfunction()

# Sets `variable` to the file names (without a suffix) of the tools marked
# `sdk`: the ones an application's configure runs, which the SDK installs.
function(gui_forms_sdk_tools variable)
    get_property(_gf_table GLOBAL PROPERTY GUI_FORMS_HOST_TOOLS)
    list(REMOVE_DUPLICATES _gf_table)
    set(_gf_names "")
    foreach(_gf_entry IN LISTS _gf_table)
        string(REPLACE "|" ";" _gf_pair "${_gf_entry}")
        list(LENGTH _gf_pair _gf_fields)
        if(_gf_fields GREATER 2)
            list(GET _gf_pair 1 _gf_file)
            list(GET _gf_pair 2 _gf_marks)
            string(REPLACE "," ";" _gf_marks "${_gf_marks}")
            if("sdk" IN_LIST _gf_marks)
                list(APPEND _gf_names "${_gf_file}")
            endif()
        endif()
    endforeach()
    set(${variable} "${_gf_names}" PARENT_SCOPE)
endfunction()
