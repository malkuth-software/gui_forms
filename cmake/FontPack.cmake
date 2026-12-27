# The embedded font pack (font pack stage 4): every bundled face of
# assets/fonts/bundled-fonts.sha256, packed by the stx_fontpack tool into the
# groups of assets/fonts/font-pack.manifest and compiled into Core as a byte
# array (src/core/resources/fonts/bundled_font_pack.cpp). It is the only font
# source the GUI.Forms runtime and GUI.Drawing's raster C API read in a
# shipped program. A build configured with GUI_FORMS_DEVELOPMENT_FONT_DIRECTORY
# first reads GUI_FORMS_FONT_DIR or else the checkout's assets/fonts, for work
# on the faces themselves. No program, bundle or package carries face files.
#
# The pack is verified twice: the tool's pack command loads its own output and
# compares every face with its input before it writes anything, and the test
# gui_forms_font_pack_round_trip loads the built pack again against the files.
# At run time each face is checked against the CRC-32 the pack stores for it.
#
# With GUI_FORMS_INSTALL_FALLBACK_FONTS off, the pack leaves out the Noto
# fallback faces (font-pack-without-fallback.manifest) and the install their
# licences; with GUI_FORMS_WEB_FALLBACK_FONTS_ON_DEMAND (browser builds) the
# pack leaves them out and the page's site carries them. No face file is installed: only the licences and attribution.
#
# A program that draws only a few faces (a web page) names its own manifest,
# GUI_FORMS_FONT_PACK_MANIFEST_FILE, in the same format: its groups and
# patterns replace the stock ones, and a bundled face no pattern matches is
# left out of the pack (a group matching no face still fails the build).
# The font set answers a left-out face as unreadable, as it answers a face a
# page has not fetched, and draws its family's fallback.
#
# The roles' faces (which face draws each FontRole, at which weight and
# slant, and which are required) come from assets/fonts/font-roles.manifest
# and are generated into bundled_face_roles.inc. A program's manifest may
# carry `role` lines in the same form; a role it names takes the program's
# faces. The configure fails, naming the face, when a required face of any
# role is not packed, when a role has no required upright face, or when a
# program's role line names a face its groups leave out, so a program's
# manifest can never start a window without its text. The role lines are
# taken out of the copy of the program's manifest that the tool reads.
#
# A cross build runs the host's tool (cmake/HostTools.cmake: stx_fontpack
# from GUI_FORMS_HOST_TOOLS_DIR); the pack's format is little-endian
# throughout, so the host writes the bytes the target reads.
#
# Needs: GUI_FORMS_BUNDLED_FONT_MANIFEST, GUI_FORMS_INSTALL_FALLBACK_FONTS and
# GUI_FORMS_FALLBACK_FONT_FILES (CMakeLists.txt), and the stx package's stx_fontpack::tool
# (cmake/Stx.cmake). Sets GUI_FORMS_FONT_PACK_RECORDS, the generated
# initializer, GUI_FORMS_FONT_PACK_FACES, the packed files, and
# GUI_FORMS_FONT_ROLE_RECORDS, the roles' faces.

option(GUI_FORMS_DEVELOPMENT_FONT_DIRECTORY
       "Development builds only: read the bundled faces from GUI_FORMS_FONT_DIR or else this checkout's assets/fonts before the embedded pack"
       OFF)
# The stx package's tool (cmake/Stx.cmake), or the host's in a cross build;
# an imported executable in COMMAND and DEPENDS runs its file.
gui_forms_host_tool_for(_gf_fontpack_tool stx_fontpack::tool)

set(_gf_font_source ${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts)
# A browser build with GUI_FORMS_WEB_FALLBACK_FONTS_ON_DEMAND packs no
# fallback face either: the page's site carries them as files
# (GUI_FORMS_ON_DEMAND_FONT_FILES, copied to <site>/gui_forms/fonts/), and
# the font set fetches each the first time text needs it
# (bundled_font_set.cpp, load_from_page).
set(_gf_pack_fallback_faces ${GUI_FORMS_INSTALL_FALLBACK_FONTS})
if(GUI_FORMS_WEB_FALLBACK_FONTS_ON_DEMAND)
    set(_gf_pack_fallback_faces OFF)
endif()
# Reads the `role` lines of a font manifest into `out`, one entry per face,
# `role|file|weight|italic|required`, in the file's order.
function(gf_font_roles_read manifest out)
    file(STRINGS ${manifest} _lines REGEX "^[ \t]*role[ \t]")
    set(_entries)
    foreach(_raw IN LISTS _lines)
        string(REPLACE "\r" "" _line "${_raw}")
        string(STRIP "${_line}" _line)
        string(REGEX REPLACE "[ \t]+" ";" _words "${_line}")
        list(LENGTH _words _count)
        if(_count LESS 4)
            message(FATAL_ERROR "${manifest}: a role line names a role, a face and a weight: ${_line}")
        endif()
        list(GET _words 1 _role)
        list(GET _words 2 _file)
        list(GET _words 3 _weight)
        if(NOT _role MATCHES "^(control|content|monospace)$")
            message(FATAL_ERROR "${manifest}: no role is called ${_role} (control, content, monospace): ${_line}")
        endif()
        if(NOT _weight MATCHES "^[1-9][0-9]*$")
            message(FATAL_ERROR "${manifest}: the weight is a number: ${_line}")
        endif()
        set(_italic false)
        set(_required true)
        set(_marks "")
        list(LENGTH _words _count)
        if(_count GREATER 4)
            list(SUBLIST _words 4 -1 _marks)
        endif()
        foreach(_mark IN LISTS _marks)
            if(_mark STREQUAL "italic")
                set(_italic true)
            elseif(_mark STREQUAL "optional")
                set(_required false)
            else()
                message(FATAL_ERROR "${manifest}: a role line's marks are italic and optional: ${_line}")
            endif()
        endforeach()
        list(APPEND _entries "${_role}|${_file}|${_weight}|${_italic}|${_required}")
    endforeach()
    set(${out} ${_entries} PARENT_SCOPE)
endfunction()

set(GUI_FORMS_FONT_PACK_MANIFEST_FILE "" CACHE FILEPATH
    "A program's own font-pack manifest: only the bundled faces its patterns match are packed (empty: the stock manifest)")
set(_gf_program_roles)
if(GUI_FORMS_FONT_PACK_MANIFEST_FILE)
    get_filename_component(GUI_FORMS_FONT_PACK_MANIFEST "${GUI_FORMS_FONT_PACK_MANIFEST_FILE}" ABSOLUTE)
    if(NOT EXISTS ${GUI_FORMS_FONT_PACK_MANIFEST})
        message(FATAL_ERROR "GUI_FORMS_FONT_PACK_MANIFEST_FILE names no file: ${GUI_FORMS_FONT_PACK_MANIFEST}")
    endif()
    # The manifest's patterns as regular expressions: `*` any run of
    # characters, `?` one, every other character itself.
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${GUI_FORMS_FONT_PACK_MANIFEST})
    file(STRINGS ${GUI_FORMS_FONT_PACK_MANIFEST} _gf_pack_lines)
    set(_gf_pack_patterns)
    set(_gf_pack_tool_lines "")
    foreach(_gf_raw_line IN LISTS _gf_pack_lines)
        string(REPLACE "\r" "" _gf_line "${_gf_raw_line}")
        string(STRIP "${_gf_line}" _gf_line)
        if(_gf_line MATCHES "^role ")
            continue()
        endif()
        string(APPEND _gf_pack_tool_lines "${_gf_line}\n")
        if(_gf_line STREQUAL "" OR _gf_line MATCHES "^#" OR _gf_line MATCHES "^group ")
            continue()
        endif()
        string(REGEX REPLACE "([][+.^$(){}|\\])" "\\\\\\1" _gf_pattern "${_gf_line}")
        string(REPLACE "*" ".*" _gf_pattern "${_gf_pattern}")
        string(REPLACE "?" "." _gf_pattern "${_gf_pattern}")
        list(APPEND _gf_pack_patterns "^${_gf_pattern}$")
    endforeach()
    # The tool reads the manifest without its role lines.
    gf_font_roles_read(${GUI_FORMS_FONT_PACK_MANIFEST} _gf_program_roles)
    set(GUI_FORMS_FONT_PACK_PROGRAM_MANIFEST ${GUI_FORMS_FONT_PACK_MANIFEST})
    set(GUI_FORMS_FONT_PACK_MANIFEST ${CMAKE_CURRENT_BINARY_DIR}/generated/bundled_fonts/font-pack.manifest)
    file(CONFIGURE OUTPUT ${GUI_FORMS_FONT_PACK_MANIFEST} CONTENT "${_gf_pack_tool_lines}" @ONLY)
elseif(_gf_pack_fallback_faces)
    set(GUI_FORMS_FONT_PACK_MANIFEST ${_gf_font_source}/font-pack.manifest)
else()
    set(GUI_FORMS_FONT_PACK_MANIFEST ${_gf_font_source}/font-pack-without-fallback.manifest)
endif()

# The packed faces: the face manifest's files, in its order, less the fallback
# faces when they are left out. Read at configure time; editing the manifest
# reconfigures.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${GUI_FORMS_BUNDLED_FONT_MANIFEST})
file(STRINGS ${GUI_FORMS_BUNDLED_FONT_MANIFEST} _gf_face_lines)
set(GUI_FORMS_FONT_PACK_FACES)
foreach(_gf_raw_line IN LISTS _gf_face_lines)
    string(REPLACE "\r" "" _gf_line "${_gf_raw_line}")
    if(NOT _gf_line MATCHES "^[0-9a-f]+  ([A-Za-z0-9._-]+)$")
        message(FATAL_ERROR "Bundled font manifest line is malformed: ${_gf_line}")
    endif()
    set(_gf_face ${CMAKE_MATCH_1})
    if(NOT _gf_pack_fallback_faces AND _gf_face IN_LIST GUI_FORMS_FALLBACK_FONT_FILES)
        continue()
    endif()
    if(GUI_FORMS_FONT_PACK_MANIFEST_FILE)
        set(_gf_face_wanted FALSE)
        foreach(_gf_pattern IN LISTS _gf_pack_patterns)
            if(_gf_face MATCHES "${_gf_pattern}")
                set(_gf_face_wanted TRUE)
                break()
            endif()
        endforeach()
        if(NOT _gf_face_wanted)
            continue()
        endif()
    endif()
    list(APPEND GUI_FORMS_FONT_PACK_FACES ${_gf_font_source}/${_gf_face})
endforeach()

# The roles' faces (bundled_face_roles.inc, the head of bundled_font_set.cpp's
# face_uses): the stock roles, a program's own in place of a role it names,
# each face checked against the pack.
set(_gf_role_source ${_gf_font_source}/font-roles.manifest)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${_gf_role_source})
gf_font_roles_read(${_gf_role_source} _gf_stock_roles)
set(_gf_packed_names)
foreach(_gf_packed IN LISTS GUI_FORMS_FONT_PACK_FACES)
    get_filename_component(_gf_packed_name ${_gf_packed} NAME)
    list(APPEND _gf_packed_names ${_gf_packed_name})
endforeach()
set(_gf_role_lines "")
foreach(_gf_role IN ITEMS control content monospace)
    set(_gf_role_entries)
    set(_gf_role_from ${_gf_role_source})
    foreach(_gf_entry IN LISTS _gf_program_roles)
        if(_gf_entry MATCHES "^${_gf_role}\\|")
            list(APPEND _gf_role_entries "${_gf_entry}")
            set(_gf_role_from ${GUI_FORMS_FONT_PACK_PROGRAM_MANIFEST})
        endif()
    endforeach()
    if(NOT _gf_role_entries)
        foreach(_gf_entry IN LISTS _gf_stock_roles)
            if(_gf_entry MATCHES "^${_gf_role}\\|")
                list(APPEND _gf_role_entries "${_gf_entry}")
            endif()
        endforeach()
    endif()
    set(_gf_role_has_regular FALSE)
    foreach(_gf_entry IN LISTS _gf_role_entries)
        string(REPLACE "|" ";" _gf_fields "${_gf_entry}")
        list(GET _gf_fields 1 _gf_role_file)
        list(GET _gf_fields 2 _gf_role_weight)
        list(GET _gf_fields 3 _gf_role_italic)
        list(GET _gf_fields 4 _gf_role_required)
        if(NOT _gf_role_file IN_LIST _gf_packed_names)
            if(_gf_role_required OR NOT _gf_role_from STREQUAL _gf_role_source)
                message(FATAL_ERROR
                    "The ${_gf_role} role's face ${_gf_role_file} (${_gf_role_from}) is not in the font pack. "
                    "Add it to a group of the program's font-pack manifest, or give the role faces of the "
                    "program's own with role lines (assets/fonts/font-roles.manifest shows the form).")
            endif()
            continue()
        endif()
        if(_gf_role_required AND NOT _gf_role_italic)
            set(_gf_role_has_regular TRUE)
        endif()
        string(APPEND _gf_role_lines
            "    {\"${_gf_role_file}\", FontRole::${_gf_role}, ${_gf_role_weight}, ${_gf_role_italic}, ${_gf_role_required}},\n")
    endforeach()
    if(NOT _gf_role_has_regular)
        message(FATAL_ERROR
            "The ${_gf_role} role has no required upright face (${_gf_role_from}); "
            "a window draws its text from it.")
    endif()
endforeach()
set(GUI_FORMS_FONT_ROLE_RECORDS ${CMAKE_CURRENT_BINARY_DIR}/generated/bundled_fonts/bundled_face_roles.inc)
file(CONFIGURE OUTPUT ${GUI_FORMS_FONT_ROLE_RECORDS} CONTENT "${_gf_role_lines}" @ONLY)

set(GUI_FORMS_FONT_PACK ${CMAKE_CURRENT_BINARY_DIR}/generated/bundled_fonts/bundled_fonts.fpk)
set(GUI_FORMS_FONT_PACK_RECORDS ${CMAKE_CURRENT_BINARY_DIR}/generated/bundled_fonts/bundled_font_pack.inc)
add_custom_command(
    OUTPUT ${GUI_FORMS_FONT_PACK}
    # The tool opens its output with fopen, which makes no directory.
    COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/generated/bundled_fonts
    COMMAND ${_gf_fontpack_tool} pack ${GUI_FORMS_FONT_PACK}
        --manifest ${GUI_FORMS_FONT_PACK_MANIFEST} ${GUI_FORMS_FONT_PACK_FACES}
    DEPENDS
        ${GUI_FORMS_FONT_PACK_FACES}
        ${GUI_FORMS_FONT_PACK_MANIFEST}
        ${_gf_fontpack_tool}
    COMMENT "Packing the bundled fonts"
    VERBATIM)
add_custom_command(
    OUTPUT ${GUI_FORMS_FONT_PACK_RECORDS}
    COMMAND ${_gf_fontpack_tool} embed ${GUI_FORMS_FONT_PACK} ${GUI_FORMS_FONT_PACK_RECORDS}
    DEPENDS ${GUI_FORMS_FONT_PACK} ${_gf_fontpack_tool}
    COMMENT "Embedding the bundled font pack"
    VERBATIM)

