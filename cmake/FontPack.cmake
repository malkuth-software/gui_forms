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
# A cross build runs the host's tool (cmake/HostTools.cmake: stx_fontpack
# from GUI_FORMS_HOST_TOOLS_DIR); the pack's format is little-endian
# throughout, so the host writes the bytes the target reads.
#
# Needs: GUI_FORMS_BUNDLED_FONT_MANIFEST, GUI_FORMS_INSTALL_FALLBACK_FONTS and
# GUI_FORMS_FALLBACK_FONT_FILES (CMakeLists.txt), and the stx package's stx_fontpack::tool
# (cmake/Stx.cmake). Sets GUI_FORMS_FONT_PACK_RECORDS, the generated
# initializer, and GUI_FORMS_FONT_PACK_FACES, the packed files.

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
set(GUI_FORMS_FONT_PACK_MANIFEST_FILE "" CACHE FILEPATH
    "A program's own font-pack manifest: only the bundled faces its patterns match are packed (empty: the stock manifest)")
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
    foreach(_gf_raw_line IN LISTS _gf_pack_lines)
        string(REPLACE "\r" "" _gf_line "${_gf_raw_line}")
        string(STRIP "${_gf_line}" _gf_line)
        if(_gf_line STREQUAL "" OR _gf_line MATCHES "^#" OR _gf_line MATCHES "^group ")
            continue()
        endif()
        string(REGEX REPLACE "([][+.^$(){}|\\])" "\\\\\\1" _gf_pattern "${_gf_line}")
        string(REPLACE "*" ".*" _gf_pattern "${_gf_pattern}")
        string(REPLACE "?" "." _gf_pattern "${_gf_pattern}")
        list(APPEND _gf_pack_patterns "^${_gf_pattern}$")
    endforeach()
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

