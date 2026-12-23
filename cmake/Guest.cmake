# The guest configuration (GUI_FORMS_GUEST; docs/user/guest-ui.md): GUI.Forms
# built to run as a guest UI inside a native view another program owns, as
# GUIForms::Guest, a static library linked into the embedder's own shared
# module (a plug-in, an extension). The rule is the high-integrity one: what a
# guest must never do is not compiled, so a reviewer checks the build.
#
# Included from CMakeLists.txt after cmake/HighIntegrity.cmake, before the
# options it settles. With the option on:
#   - GUI_FORMS_GUEST_BUILD=1 is a compile definition of every target of this
#     tree and a PUBLIC definition of GUIForms::Guest, so a consumer compiles
#     the same declarations. It compiles out the environment reads
#     (gui_forms/detail/environment.hpp), every capability outside the
#     guest's rectangle (guest_withheld_capabilities), every native dialog
#     but the file-open chooser (HostServices::show_dialog), and MCP;
#   - GUI_FORMS_MCP is off (an MCP door is process-wide);
#   - the C ABI library is not built (GUI_FORMS_BUILD_C_ABI is off): it is a
#     whole program's GUI.Forms in a shared library of its own, and has no
#     guest entry;
#   - every object is position-independent and its symbols hidden (the
#     guest's, the C++ runtime's inline functions' and STXlib's), so that two
#     modules holding GUI.Forms in one process share nothing;
#   - the stx package is built with STXLIB_STATE_PRIVATE (STXlib's
#     module_release.hpp): STXlib's state is private to the module and
#     released at its unload, and ManagedThread refuses
#     (ManagedThreadStart::refused_in_guest);
#   - Objective-C++ units force-include src/surface/macos/macos_objc_names.h
#     with GUI_FORMS_OBJC_PREFIX. The macOS host is compiled once more into
#     every guest module (gui_forms_guest_module), with the module's own
#     prefix (OBJC_PREFIX, default the target's name), so that two modules
#     in one process register different classes.
#
# gui_forms_guest_module(<target> [OBJC_PREFIX <prefix>]) makes a MODULE or
# SHARED library target an embedder's module: it links GUIForms::Guest, hides every symbol the module
# does not export, links the C++ runtime statically where the platform
# allows (Linux), keeps it local, and gives the module STXlib's allocator as
# its operator new (src/runtime/program_allocator: valid here because the
# module's C++ runtime is its own), so that every allocation inside the
# module is the module's, released with it.

option(GUI_FORMS_GUEST "Build GUIForms::Guest: GUI.Forms as a guest UI inside another program's native view" OFF)
set(GUI_FORMS_GUEST_STX_ARGUMENTS "")

# A tree that only needs the functions below (the gui_forms_tests tree, over a
# guest test cache) sets GUI_FORMS_GUEST_FUNCTIONS_ONLY before including this
# file: the settings are then the cache's, already made.
if(GUI_FORMS_GUEST AND NOT GUI_FORMS_GUEST_FUNCTIONS_ONLY)
    if(GUI_FORMS_HIGH_INTEGRITY)
        message(FATAL_ERROR "GUI_FORMS_GUEST and GUI_FORMS_HIGH_INTEGRITY are separate configurations; "
                            "configure one of them")
    endif()
    if(EMSCRIPTEN)
        message(FATAL_ERROR "GUI_FORMS_GUEST has no browser host: a page is not a native view")
    endif()
    if(DEFINED CACHE{GUI_FORMS_MCP} AND GUI_FORMS_MCP)
        message(FATAL_ERROR "GUI_FORMS_GUEST needs GUI_FORMS_MCP=OFF (an MCP door is process-wide); "
                            "the cache holds ON")
    endif()
    set(GUI_FORMS_MCP OFF CACHE BOOL "Build the automation and MCP capability" FORCE)
    set(GUI_FORMS_BUILD_C_ABI OFF CACHE BOOL "Build the C ABI library (cmake/CAbi.cmake)" FORCE)
    add_compile_definitions(GUI_FORMS_GUEST_BUILD=1)
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
    set(CMAKE_C_VISIBILITY_PRESET hidden)
    set(CMAKE_CXX_VISIBILITY_PRESET hidden)
    set(CMAKE_OBJCXX_VISIBILITY_PRESET hidden)
    set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)
    list(APPEND GUI_FORMS_GUEST_STX_ARGUMENTS -DSTXLIB_STATE_PRIVATE=ON)
    set(GUI_FORMS_OBJC_PREFIX "GUIFormsGuest_" CACHE STRING
        "The prefix of this guest build's Objective-C class names (a C identifier)")
    if(NOT GUI_FORMS_OBJC_PREFIX MATCHES "^[A-Za-z_][A-Za-z0-9_]*$")
        message(FATAL_ERROR "GUI_FORMS_OBJC_PREFIX='${GUI_FORMS_OBJC_PREFIX}' is not a C identifier")
    endif()
    if(APPLE)
        add_compile_options(
            "$<$<COMPILE_LANGUAGE:OBJCXX>:SHELL:-include ${CMAKE_CURRENT_LIST_DIR}/../src/surface/macos/macos_objc_names.h>")
        # The tree's own targets. A guest module compiles the host again under
        # its own prefix (gui_forms_guest_module), so it takes this one not at all.
        string(CONCAT _gf_guest_tree_objcxx "$<AND:$<COMPILE_LANGUAGE:OBJCXX>,"
                      "$<NOT:$<BOOL:$<TARGET_PROPERTY:GUI_FORMS_GUEST_MODULE>>>>")
        add_compile_definitions("$<${_gf_guest_tree_objcxx}:GUI_FORMS_OBJC_PREFIX=${GUI_FORMS_OBJC_PREFIX}>")
    endif()
endif()

# The stxlib::state of a guest build is private to the module (cmake/Stx.cmake
# calls this after find_package(stxlib)): a package built without
# STXLIB_STATE_PRIVATE is refused.
function(gui_forms_guest_check_stxlib_state)
    if(NOT GUI_FORMS_GUEST)
        return()
    endif()
    get_target_property(_gf_definitions stxlib::state INTERFACE_COMPILE_DEFINITIONS)
    if(NOT _gf_definitions MATCHES "(^|;)STXLIB_STATE_PRIVATE(;|=|$)")
        message(FATAL_ERROR "GUI_FORMS_GUEST needs an stx package whose stxlib::state is built with "
                            "STXLIB_STATE_PRIVATE (cmake/Stx.cmake passes it when it builds the package; a "
                            "package given through GUI_FORMS_STX_PREFIX must have been built so)")
    endif()
endfunction()

function(gui_forms_guest_module target)
    cmake_parse_arguments(PARSE_ARGV 1 _gf_guest "" "OBJC_PREFIX" "")
    if(NOT GUI_FORMS_GUEST)
        message(FATAL_ERROR "gui_forms_guest_module: configure with GUI_FORMS_GUEST=ON")
    endif()
    get_target_property(_gf_type ${target} TYPE)
    if(NOT _gf_type STREQUAL "MODULE_LIBRARY" AND NOT _gf_type STREQUAL "SHARED_LIBRARY")
        message(FATAL_ERROR "gui_forms_guest_module: ${target} is a ${_gf_type}; a guest lives in a MODULE or "
                            "SHARED library the embedder loads")
    endif()
    # Plain target names: the same in this tree and in a tree that imports
    # its targets (the gui_forms_tests cache).
    target_link_libraries(${target} PRIVATE gui_forms_guest)
    set_target_properties(${target} PROPERTIES
        GUI_FORMS_GUEST_MODULE ON
        C_VISIBILITY_PRESET hidden
        CXX_VISIBILITY_PRESET hidden
        OBJCXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        POSITION_INDEPENDENT_CODE ON)
    set(_gf_root "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/..")
    target_compile_definitions(${target} PRIVATE GUI_FORMS_GUEST_BUILD=1)
    # The module's operator new is STXlib's allocator: its C++ runtime is its
    # own (below), so the replacement binds only inside the module.
    target_sources(${target} PRIVATE "${_gf_root}/src/runtime/program_allocator/program_allocator_replacement.cpp")
    target_link_libraries(${target} PRIVATE gui_forms_memory stxlib::boundary stxlib::state)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" OR CMAKE_SYSTEM_NAME STREQUAL "FreeBSD")
        # The C++ runtime linked in and every archive's symbols kept local;
        # the module binds its own definitions first.
        target_link_options(${target} PRIVATE -static-libstdc++ -static-libgcc
                            "LINKER:--exclude-libs,ALL" "LINKER:-Bsymbolic" "LINKER:--no-undefined")
    elseif(APPLE)
        # The macOS host is compiled into the module itself, with the
        # module's own Objective-C class prefix (macos_objc_names.h): the
        # Objective-C runtime's one class namespace per process would
        # otherwise hold two modules' classes under one name.
        set(_gf_prefix "${_gf_guest_OBJC_PREFIX}")
        if(_gf_prefix STREQUAL "")
            string(MAKE_C_IDENTIFIER "${target}_" _gf_prefix)
        endif()
        set(GUI_FORMS_GUEST ON)
        include("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/MacosHostSources.cmake")
        set(_gf_sources ${GUI_FORMS_MACOS_HOST_SOURCES})
        list(TRANSFORM _gf_sources PREPEND "${_gf_root}/")
        target_sources(${target} PRIVATE ${_gf_sources} $<TARGET_OBJECTS:gui_forms_sealed_pages_objects>)
        target_include_directories(${target} PRIVATE "${_gf_root}/src/host/macos" "${_gf_root}/include")
        target_compile_options(${target} PRIVATE
            "$<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>"
            "$<$<COMPILE_LANGUAGE:OBJCXX>:SHELL:-include ${_gf_root}/src/surface/macos/macos_objc_names.h>")
        target_compile_definitions(${target} PRIVATE "$<$<COMPILE_LANGUAGE:OBJCXX>:GUI_FORMS_OBJC_PREFIX=${_gf_prefix}>")
        target_link_libraries(${target} PRIVATE "-framework AppKit" "-framework QuartzCore" "-framework CoreGraphics"
                              "-framework UniformTypeIdentifiers" "-framework CoreFoundation" "-framework IOKit")
        if(NOT GUI_FORMS_HIGH_INTEGRITY)
            target_link_libraries(${target} PRIVATE "-framework UserNotifications")
        endif()
        # The system libc++ is shared on macOS: the replacement's definitions
        # are hidden in the module, so its own references bind to them at
        # link time (two-level namespace) and the process's stay libc++'s.
        target_link_options(${target} PRIVATE "LINKER:-dead_strip")
    endif()
    # Windows: a DLL's operator new is its own already (the PE import model),
    # with the runtime of this build (CMAKE_MSVC_RUNTIME_LIBRARY).
endfunction()
