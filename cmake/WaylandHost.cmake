# The native Wayland host beside the X11 host (docs/user/native-hosts.md,
# "Linux (Wayland)"): libwayland-client and wayland-cursor, xkbcommon, and
# the protocols' client code, which wayland-scanner writes at build time
# from wayland-protocols' XML (1.32 or later: cursor-shape-v1 and
# fractional-scale-v1 are in staging there).
#
# gui_forms_add_wayland_host(<target>) adds the host's sources and the
# generated code to <target> (gui_forms_host_linux) and defines
# GUI_FORMS_HAVE_WAYLAND there; it sets GUI_FORMS_WAYLAND_HOST_BUILT in the
# caller's scope when it did. Without the packages the X11 host builds
# alone, with a status message.

function(gui_forms_add_wayland_host target)
    set(GUI_FORMS_WAYLAND_HOST_BUILT OFF PARENT_SCOPE)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(GUI_FORMS_WAYLAND IMPORTED_TARGET wayland-client wayland-cursor xkbcommon)
    pkg_check_modules(GUI_FORMS_WAYLAND_PROTOCOLS wayland-protocols>=1.32)
    pkg_check_modules(GUI_FORMS_WAYLAND_SCANNER wayland-scanner)
    if(NOT GUI_FORMS_WAYLAND_FOUND OR NOT GUI_FORMS_WAYLAND_PROTOCOLS_FOUND OR NOT GUI_FORMS_WAYLAND_SCANNER_FOUND)
        message(STATUS "GUI.Forms: the Wayland host is not built (it needs wayland-client, wayland-cursor, "
                       "xkbcommon, wayland-protocols 1.32 or later and wayland-scanner)")
        return()
    endif()
    pkg_get_variable(_gf_protocols wayland-protocols pkgdatadir)
    pkg_get_variable(_gf_scanner wayland-scanner wayland_scanner)
    if(NOT _gf_scanner)
        find_program(_gf_scanner wayland-scanner)
    endif()
    if(NOT _gf_protocols OR NOT _gf_scanner)
        message(STATUS "GUI.Forms: the Wayland host is not built (wayland-protocols' data or wayland-scanner not found)")
        return()
    endif()
    # Each protocol's XML, by the stem its header and code are named after.
    # tablet-unstable-v2 is generated for cursor-shape-v1, whose code names
    # zwp_tablet_tool_v2.
    set(_gf_protocol_files
        "xdg-shell|stable/xdg-shell/xdg-shell.xml"
        "viewporter|stable/viewporter/viewporter.xml"
        "presentation-time|stable/presentation-time/presentation-time.xml"
        "fractional-scale-v1|staging/fractional-scale/fractional-scale-v1.xml"
        "cursor-shape-v1|staging/cursor-shape/cursor-shape-v1.xml"
        "tablet-unstable-v2|unstable/tablet/tablet-unstable-v2.xml"
        "pointer-gestures-unstable-v1|unstable/pointer-gestures/pointer-gestures-unstable-v1.xml"
        "xdg-decoration-unstable-v1|unstable/xdg-decoration/xdg-decoration-unstable-v1.xml")
    set(_gf_generated "${CMAKE_CURRENT_BINARY_DIR}/wayland_protocols")
    file(MAKE_DIRECTORY "${_gf_generated}")
    set(_gf_protocol_sources)
    set(_gf_protocol_headers)
    foreach(_gf_entry IN LISTS _gf_protocol_files)
        string(REPLACE "|" ";" _gf_parts "${_gf_entry}")
        list(GET _gf_parts 0 _gf_stem)
        list(GET _gf_parts 1 _gf_relative)
        set(_gf_xml "${_gf_protocols}/${_gf_relative}")
        if(NOT EXISTS "${_gf_xml}")
            message(STATUS "GUI.Forms: the Wayland host is not built (${_gf_xml} is missing)")
            return()
        endif()
        set(_gf_header "${_gf_generated}/${_gf_stem}-client-protocol.h")
        set(_gf_code "${_gf_generated}/${_gf_stem}-protocol.c")
        add_custom_command(OUTPUT "${_gf_header}"
            COMMAND "${_gf_scanner}" client-header "${_gf_xml}" "${_gf_header}"
            DEPENDS "${_gf_xml}" VERBATIM)
        add_custom_command(OUTPUT "${_gf_code}"
            COMMAND "${_gf_scanner}" private-code "${_gf_xml}" "${_gf_code}"
            DEPENDS "${_gf_xml}" VERBATIM)
        list(APPEND _gf_protocol_sources "${_gf_code}")
        list(APPEND _gf_protocol_headers "${_gf_header}")
    endforeach()
    # The generated code is C, and libwayland's own: built apart, without
    # the project's C++ warnings.
    add_library(gui_forms_wayland_protocols OBJECT ${_gf_protocol_sources} ${_gf_protocol_headers})
    set_target_properties(gui_forms_wayland_protocols PROPERTIES POSITION_INDEPENDENT_CODE ON LINKER_LANGUAGE C)
    target_include_directories(gui_forms_wayland_protocols PRIVATE "${_gf_generated}")
    target_link_libraries(gui_forms_wayland_protocols PRIVATE PkgConfig::GUI_FORMS_WAYLAND)
    target_sources(${target} PRIVATE
        $<TARGET_OBJECTS:gui_forms_wayland_protocols>
        src/host/linux/wayland/wayland_rules.cpp
        src/surface/linux/wayland/wayland_host.cpp
        src/surface/linux/wayland/wayland_window.cpp
        src/surface/linux/wayland/wayland_input.cpp
        src/surface/linux/wayland/wayland_services.cpp
        src/surface/linux/wayland/wayland_dialogs.cpp)
    add_dependencies(${target} gui_forms_wayland_protocols)
    target_include_directories(${target} PRIVATE "${_gf_generated}")
    target_compile_definitions(${target} PRIVATE GUI_FORMS_HAVE_WAYLAND=1)
    target_link_libraries(${target} PRIVATE PkgConfig::GUI_FORMS_WAYLAND)
    set(GUI_FORMS_WAYLAND_HOST_BUILT ON PARENT_SCOPE)
endfunction()
