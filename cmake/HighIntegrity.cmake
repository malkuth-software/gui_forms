# The high-integrity configuration (GUI_FORMS_HIGH_INTEGRITY, owner,
# 2026-11-16). Its rule is "not compiled", never "disabled": every function
# that takes bytes from outside the program, or reaches outside it, is left
# out of the libraries and out of the C ABI's tables, so a reviewer checks
# the build (the symbols its objects define and import), not the program's
# behaviour at run time.
#
# Included from CMakeLists.txt before the options it settles. With the
# option on:
#   - GUI_FORMS_HIGH_INTEGRITY=1 is a compile definition of every target of
#     this tree (Core, Controls, Drawing, every host, the C ABI) and a PUBLIC
#     definition of Core, so a consumer compiles the same declarations
#     (GUIFormsConfig.cmake carries it to an installed consumer);
#   - each setting in _gf_high_integrity_settings below takes its required
#     value (the XML storage sizes in _gf_high_integrity_xml_sizes are the
#     exception: sizes with defaults a deployment may change); a cache entry that already holds another value (given with -D,
#     or left by an earlier configure) stops the configure, naming the
#     setting, the value it needs and why;
#   - the stx package is built with STXlib's own allocator (stx_minmallocpp)
#     and without math dispatch (one code path); cmake/Stx.cmake records the
#     choice in the package's stamp, so a package built otherwise is refused;
#   - the build is Release with the C++ runtime linked statically, so every
#     program is one module pruned by the linker (CMakeLists.txt: every
#     function and datum in its own section, -dead_strip on Mach-O,
#     --gc-sections elsewhere, and ThinLTO: GUI_FORMS_LTO is off by default
#     since 2026-11-29, so that the SDK carries plain machine code, and this
#     configuration turns it on. Every platform links with lld of the pinned
#     LLVM (cmake/llvm.cmake, cmake/llvm-windows-msvc.cmake), which reads
#     its bitcode, so it applies on macOS and Linux as well as Windows).
#     A high-integrity program holds exactly what it reaches (owner,
#     2026-11-16), and its symbols are the proof
#     (gui_forms_high_integrity_surface checks a linked example program).
#
# What is compiled out is only what a program would reach without asking for
# it: environment and user-locale reads at start-up, host defaults (the
# hosts' virtual services, drops from other programs, frame capture), motion,
# the theme request read from the arguments and environment, and the C ABI
# table entries (null slots), which a table keeps reachable whatever the
# program calls. An entry a program must call itself (application fonts,
# user themes, inline styles) stays compiled and is pruned
# from every program that does not call it.
#
# GUI_FORMS_HIGH_INTEGRITY_ALLOW_CLIPBOARD_TEXT is the one allowance so far:
# with it, HostServices keeps read_clipboard_text and write_clipboard_text
# (and the C ABI's two host slots). It means nothing without the option.
#
# GUI_FORMS_BUILD_C_ABI (default ON) leaves the C ABI library out of any
# build when OFF. Whether a high-integrity build may carry the C ABI is the
# owner's open question, so this file neither forces nor refuses it; a
# high-integrity C ABI has null slots where the entries are compiled out.
#
# The Gallery and the demonstrations call entries this configuration
# removes, so they are off here. The test suite does too: gui_forms_tests,
# given a test cache of this configuration (GUI_FORMS_TEST_CACHE), builds the
# high-integrity tests alone (its cmake/HighIntegrityTests.cmake). The form compiler and the theme check stay: they are
# build-time programs that build steps run (gui_forms_add_form,
# gui_forms_add_theme_check), executables of their own that no program links.
# The Gallery's lab form compiler is not built.

option(GUI_FORMS_HIGH_INTEGRITY
       "Leave out of the build everything that takes outside bytes or reaches outside the program (cmake/HighIntegrity.cmake)"
       OFF)
option(GUI_FORMS_HIGH_INTEGRITY_ALLOW_CLIPBOARD_TEXT
       "With GUI_FORMS_HIGH_INTEGRITY: keep the host's clipboard text services" OFF)
option(GUI_FORMS_BUILD_C_ABI "Build the C ABI library (cmake/CAbi.cmake)" ON)
# Bounded memory (STXC G1; ledger B3 F1): STXlib's allocator serves every
# allocation from one block of GUI_FORMS_HIGH_INTEGRITY_MEMORY_BYTES and
# refuses once it is full (stxlib src/hosted/fixed_region/
# minmallocpp_os_fixed.cpp). The value picks where the block lives: static
# (the program image), main (main's frame, handed over with
# stxlib::give_fixed_region before the first allocation) or reserved (one
# host reservation at start-up, never another). OFF keeps the host's address
# space. Nothing in GUI.Forms' code changes; its own structures stop through
# fail_fast when the block is full, content allocations fail with their
# named failure. static and main need STXlib's compact regions on 64-bit
# hosts (not yet; see the fixed-region backend's comment), so 64-bit builds
# use reserved today. Size the block from the post-start-up measurement
# (library_memory.cpp, GUI_FORMS_ALLOCATION_SITES).
set(GUI_FORMS_HIGH_INTEGRITY_MEMORY OFF CACHE STRING
    "With GUI_FORMS_HIGH_INTEGRITY: one fixed memory block (OFF, static, main or reserved)")
set_property(CACHE GUI_FORMS_HIGH_INTEGRITY_MEMORY PROPERTY STRINGS OFF static main reserved)
set(GUI_FORMS_HIGH_INTEGRITY_MEMORY_BYTES 268435456 CACHE STRING
    "With GUI_FORMS_HIGH_INTEGRITY_MEMORY: the block's size in bytes")
# The block's growable area (stxlib STXLIB_MINMALLOCPP_FIXED_GROWABLE_BYTES;
# include/stxlib/growable_block.hpp): address space of its own for the
# window rasters, each reserved for the largest screen at scale 2
# (src/render/skia/raster/skia_raster.cpp), so the heap cannot fragment
# it. Its commits count against GUI_FORMS_HIGH_INTEGRITY_MEMORY_BYTES. 0:
# the rasters share the heap's address space.
set(GUI_FORMS_HIGH_INTEGRITY_GROWABLE_BYTES 0 CACHE STRING
    "With GUI_FORMS_HIGH_INTEGRITY_MEMORY: the block's growable area in bytes (0 for none)")

if(NOT GUI_FORMS_HIGH_INTEGRITY)
    if(NOT GUI_FORMS_HIGH_INTEGRITY_MEMORY STREQUAL "OFF")
        message(FATAL_ERROR "GUI_FORMS_HIGH_INTEGRITY_MEMORY is part of the high-integrity configuration; "
                            "it needs GUI_FORMS_HIGH_INTEGRITY=ON")
    endif()
    if(GUI_FORMS_HIGH_INTEGRITY_ALLOW_CLIPBOARD_TEXT)
        message(FATAL_ERROR "GUI_FORMS_HIGH_INTEGRITY_ALLOW_CLIPBOARD_TEXT is an allowance of the "
                            "high-integrity configuration; it needs GUI_FORMS_HIGH_INTEGRITY=ON")
    endif()
    return()
endif()

# Whether this tree is sanitized: STXlib's allocator is then the host's,
# which the sanitizers intercept (STXlib's own default in a sanitized tree).
set(_gf_high_integrity_sanitized OFF)
if(CMAKE_CXX_FLAGS MATCHES "-fsanitize=")
    set(_gf_high_integrity_sanitized ON)
endif()

# Each record: the cache entry, the value it must hold, its type, and why
# (no semicolon in a reason: CMake would split the record there).
# A boolean compares by truth (ON, 1, TRUE and YES agree); a string by text.
set(_gf_high_integrity_settings
    "GUI_FORMS_HARDENING|ON|BOOL|the hardening flags are part of the configuration (cmake/Hardening.cmake)"
    "GUI_FORMS_MCP|OFF|BOOL|the automation serves another process's requests over MCP"
    "GUI_FORMS_MCP_TEST_CONTROLS|OFF|BOOL|the automation is not built"
    "GUI_FORMS_DEVELOPMENT_FONT_DIRECTORY|OFF|BOOL|faces come from the embedded font pack only"
    "GUI_FORMS_BUILD_AUDIO|OFF|BOOL|the audio service decodes sound files from outside the program"
    "GUI_FORMS_BUILD_AUDIO_LOOP_TRANSPORT|OFF|BOOL|the loop transport is a development channel"
    "GUI_FORMS_BUILD_PREPARED_TEXT|OFF|BOOL|the prepared-text service is a development service"
    "GUI_FORMS_BUILD_TEXT_MASKS|OFF|BOOL|the text-mask service is a development service"
    "GUI_FORMS_BUILD_GALLERY_MODEL|OFF|BOOL|the Gallery model calls entries this configuration removes"
    "GUI_FORMS_INSTALL_GALLERY_MODEL|OFF|BOOL|the Gallery model calls entries this configuration removes"
    "STXLIB_MATH_DISPATCH|OFF|BOOL|STXlib's math takes one code path, chosen at build time"
    "STXLIB_CRC32C_DISPATCH|OFF|BOOL|STXlib's CRC-32C takes one code path, chosen at build time"
    "STXLIB_XML_BOUNDED_ONLY|ON|BOOL|XML is read and written only in storage set up at start-up (src/core/xml/xml_document)"
    "GUI_FORMS_LTO|ON|BOOL|link-time optimisation prunes across modules (lld of the pinned LLVM on every platform)")
if(NOT _gf_high_integrity_sanitized)
    list(APPEND _gf_high_integrity_settings
        "STXLIB_ALLOCATOR|stx_minmallocpp|STRING|STXlib's memory comes from its own allocator")
endif()

set(_gf_high_integrity_conflicts "")
foreach(_gf_high_integrity_record IN LISTS _gf_high_integrity_settings)
    string(REPLACE "|" ";" _gf_high_integrity_fields "${_gf_high_integrity_record}")
    list(GET _gf_high_integrity_fields 0 _gf_high_integrity_name)
    list(GET _gf_high_integrity_fields 1 _gf_high_integrity_value)
    list(GET _gf_high_integrity_fields 2 _gf_high_integrity_type)
    list(GET _gf_high_integrity_fields 3 _gf_high_integrity_reason)
    if(DEFINED CACHE{${_gf_high_integrity_name}})
        set(_gf_high_integrity_given "$CACHE{${_gf_high_integrity_name}}")
        set(_gf_high_integrity_agrees OFF)
        if(_gf_high_integrity_type STREQUAL "BOOL")
            if(_gf_high_integrity_value AND _gf_high_integrity_given)
                set(_gf_high_integrity_agrees ON)
            elseif(NOT _gf_high_integrity_value AND NOT _gf_high_integrity_given)
                set(_gf_high_integrity_agrees ON)
            endif()
        elseif(_gf_high_integrity_given STREQUAL _gf_high_integrity_value)
            set(_gf_high_integrity_agrees ON)
        endif()
        if(NOT _gf_high_integrity_agrees)
            string(APPEND _gf_high_integrity_conflicts
                   "\n  ${_gf_high_integrity_name}=${_gf_high_integrity_given}: needs "
                   "${_gf_high_integrity_value} (${_gf_high_integrity_reason})")
        endif()
    else()
        set(${_gf_high_integrity_name} "${_gf_high_integrity_value}" CACHE ${_gf_high_integrity_type}
            "Settled by GUI_FORMS_HIGH_INTEGRITY: ${_gf_high_integrity_reason}")
    endif()
endforeach()
# A pruned, one-module program needs a Release build (the pruning flags are
# Release's) and a static C++ runtime (cmake/llvm.cmake decides it).
if(NOT CMAKE_BUILD_TYPE STREQUAL "Release")
    string(APPEND _gf_high_integrity_conflicts
           "\n  CMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}: needs Release (the linker pruning is Release's)")
endif()
if(DEFINED GUI_FORMS_STATIC_CXX_RUNTIME AND NOT GUI_FORMS_STATIC_CXX_RUNTIME)
    string(APPEND _gf_high_integrity_conflicts
           "\n  GUI_FORMS_STATIC_CXX_RUNTIME=OFF: needs the C++ runtime linked statically (cmake/llvm.cmake)")
endif()
if(NOT _gf_high_integrity_conflicts STREQUAL "")
    message(FATAL_ERROR "GUI_FORMS_HIGH_INTEGRITY=ON contradicts these settings:"
                        "${_gf_high_integrity_conflicts}\n"
                        "Remove them from the command line (or the cache), or configure without "
                        "GUI_FORMS_HIGH_INTEGRITY.")
endif()

# What cmake/Stx.cmake passes to the stx package build, and records in its
# stamp. STXLIB_XML_BOUNDED_ONLY leaves stxlib::xml with only its bounded
# forms (Storage and the Writer over a caller's block), a PUBLIC definition
# of stxlib_algorithms that GUI.Forms' XML consumers check
# (xml_document.hpp refuses a high-integrity build without it); sanitized
# trees too, since the bounded forms allocate nothing either way. Core
# links stxlib::algorithms privately, so it passes that interface definition
# on to the in-tree targets that include its XML headers (the form compiler
# among them), and the configure refuses a package without it
# (CMakeLists.txt, beside Core's high-integrity definitions).
set(GUI_FORMS_HIGH_INTEGRITY_STX_ARGUMENTS -DSTXLIB_MATH_DISPATCH=OFF -DSTXLIB_CRC32C_DISPATCH=OFF
    -DSTXLIB_XML_BOUNDED_ONLY=ON)
if(NOT GUI_FORMS_HIGH_INTEGRITY_MEMORY MATCHES "^(OFF|static|main|reserved)$")
    message(FATAL_ERROR "GUI_FORMS_HIGH_INTEGRITY_MEMORY must be OFF, static, main or reserved")
endif()
if(NOT GUI_FORMS_HIGH_INTEGRITY_MEMORY_BYTES MATCHES "^[0-9]+$")
    message(FATAL_ERROR "GUI_FORMS_HIGH_INTEGRITY_MEMORY_BYTES must be a decimal byte count")
endif()
if(NOT GUI_FORMS_HIGH_INTEGRITY_GROWABLE_BYTES MATCHES "^[0-9]+$")
    message(FATAL_ERROR "GUI_FORMS_HIGH_INTEGRITY_GROWABLE_BYTES must be a decimal byte count")
endif()
if(NOT _gf_high_integrity_sanitized)
    list(APPEND GUI_FORMS_HIGH_INTEGRITY_STX_ARGUMENTS -DSTXLIB_ALLOCATOR=stx_minmallocpp)
    if(NOT GUI_FORMS_HIGH_INTEGRITY_MEMORY STREQUAL "OFF")
        list(APPEND GUI_FORMS_HIGH_INTEGRITY_STX_ARGUMENTS
             -DSTXLIB_MINMALLOCPP_FIXED_REGION=${GUI_FORMS_HIGH_INTEGRITY_MEMORY}
             -DSTXLIB_MINMALLOCPP_FIXED_BYTES=${GUI_FORMS_HIGH_INTEGRITY_MEMORY_BYTES}
             -DSTXLIB_MINMALLOCPP_FIXED_GROWABLE_BYTES=${GUI_FORMS_HIGH_INTEGRITY_GROWABLE_BYTES})
        message(STATUS "GUI.Forms high integrity: memory from one ${GUI_FORMS_HIGH_INTEGRITY_MEMORY} block of "
                       "${GUI_FORMS_HIGH_INTEGRITY_MEMORY_BYTES} bytes")
    endif()
else()
    message(STATUS "GUI.Forms high integrity: sanitized tree, so STXlib keeps the host allocator "
                   "the sanitizers intercept")
endif()

# The XML storage sizes (src/core/xml/xml_document/xml_document.hpp). Unlike
# the settings above, which a configuration must hold, these are sizes a
# deployment picks for its own forms: each cache entry is empty by default,
# which keeps XmlStorageSizes' default there (the one place the defaults
# are written), and takes any positive decimal value. Each record: the
# cache entry (GUI_FORMS_HIGH_INTEGRITY_ prefix left off) and what it
# sizes. The values reach the code through one generated header,
# GUI_FORMS_HIGH_INTEGRITY_XML_CONFIGURATION_DIR/
# gui_forms_xml_storage_configuration.hpp, not through definitions (STXC D1
# macro pass: no size is a macro). It holds a consteval
# configured_xml_storage_sizes that sets each size given, as the
# XmlStorageSizes member named by the entry in lower case without XML_
# (XML_FORM_NODES sets form_nodes), by brace initialisation, so a value too
# large for the member does not compile. The directory is an include
# directory of every target here and a PUBLIC one of Core, so the test
# cache carries the header to gui_forms_tests. A document past a size gets
# that reader's named refusal (xml.too_many_nodes and its kin). The
# defaults hold about 4.55 MiB of static storage on a 64-bit host.
set(_gf_high_integrity_xml_sizes
    "XML_FORM_NODES|elements and text nodes of one form document (default 2048)"
    "XML_FORM_ATTRIBUTES|attributes of one form document (default 8192)"
    "XML_FORM_ARENA_BYTES|decoded text and names of one form document (default 262144)"
    "XML_CONTROL_NODES|elements and text nodes of one control document (default 2048)"
    "XML_CONTROL_ATTRIBUTES|attributes of one control document (default 8192)"
    "XML_CONTROL_ARENA_BYTES|decoded text and names of one control document (default 262144)"
    "XML_LOCALE_NODES|elements and text nodes of one locale file (default 8192)"
    "XML_LOCALE_ATTRIBUTES|attributes of one locale file (default 16384)"
    "XML_LOCALE_ARENA_BYTES|decoded text and names of one locale file (default 262144: a realistic locale, not the 1 MiB input ceiling)"
    "XML_DOCK_NODES|elements and text nodes of one dock layout (default 4096)"
    "XML_DOCK_ATTRIBUTES|attributes of one dock layout (default 16384)"
    "XML_DOCK_ARENA_BYTES|decoded text and names of one dock layout (default 262144)"
    "XML_COMPOSITE_WRITER_BYTES|the text one composite's children write (default 262144)"
    "XML_LOCALE_WRITER_BYTES|the text one locale file writes (default 262144)"
    "XML_DOCK_WRITER_BYTES|the text one dock layout writes (default 262144)")
set(_gf_high_integrity_xml_assignments "")
foreach(_gf_high_integrity_record IN LISTS _gf_high_integrity_xml_sizes)
    string(REPLACE "|" ";" _gf_high_integrity_fields "${_gf_high_integrity_record}")
    list(GET _gf_high_integrity_fields 0 _gf_high_integrity_name)
    list(GET _gf_high_integrity_fields 1 _gf_high_integrity_reason)
    set(GUI_FORMS_HIGH_INTEGRITY_${_gf_high_integrity_name} "" CACHE STRING
        "With GUI_FORMS_HIGH_INTEGRITY: ${_gf_high_integrity_reason}; empty keeps the default")
    set(_gf_high_integrity_given "${GUI_FORMS_HIGH_INTEGRITY_${_gf_high_integrity_name}}")
    if(_gf_high_integrity_given STREQUAL "")
        continue()
    endif()
    if(NOT _gf_high_integrity_given MATCHES "^[1-9][0-9]*$")
        message(FATAL_ERROR "GUI_FORMS_HIGH_INTEGRITY_${_gf_high_integrity_name}=${_gf_high_integrity_given}: "
                            "needs a positive decimal count, or empty for the default (${_gf_high_integrity_reason})")
    endif()
    string(REGEX REPLACE "^XML_" "" _gf_high_integrity_member "${_gf_high_integrity_name}")
    string(TOLOWER "${_gf_high_integrity_member}" _gf_high_integrity_member)
    string(APPEND _gf_high_integrity_xml_assignments
           "    sizes.${_gf_high_integrity_member} = decltype(sizes.${_gf_high_integrity_member}){"
           "${_gf_high_integrity_given}U};\n")
endforeach()
set(GUI_FORMS_HIGH_INTEGRITY_XML_CONFIGURATION_DIR "${CMAKE_BINARY_DIR}/generated/high_integrity_xml")
file(CONFIGURE OUTPUT "${GUI_FORMS_HIGH_INTEGRITY_XML_CONFIGURATION_DIR}/gui_forms_xml_storage_configuration.hpp"
     CONTENT [=[#pragma once

// Generated by cmake/HighIntegrity.cmake from the
// GUI_FORMS_HIGH_INTEGRITY_XML_* cache entries; edit those, not this file.
// The XML storage sizes this high-integrity build was configured with:
// each size given replaces XmlStorageSizes' default
// (src/core/xml/xml_document/xml_document.hpp), the rest keep it.

namespace gui_forms::detail::xml_storage_configuration {

template <typename Sizes>
[[nodiscard]] consteval Sizes configured_xml_storage_sizes(Sizes sizes) noexcept {
@_gf_high_integrity_xml_assignments@    return sizes;
}

} // namespace gui_forms::detail::xml_storage_configuration
]=] @ONLY)
include_directories("${GUI_FORMS_HIGH_INTEGRITY_XML_CONFIGURATION_DIR}")

add_compile_definitions(GUI_FORMS_HIGH_INTEGRITY=1)
if(GUI_FORMS_HIGH_INTEGRITY_ALLOW_CLIPBOARD_TEXT)
    add_compile_definitions(GUI_FORMS_HIGH_INTEGRITY_ALLOW_CLIPBOARD_TEXT=1)
endif()
if(GUI_FORMS_HIGH_INTEGRITY_ALLOW_CLIPBOARD_TEXT)
    message(STATUS "GUI.Forms high integrity: on, clipboard text allowed")
else()
    message(STATUS "GUI.Forms high integrity: on")
endif()
