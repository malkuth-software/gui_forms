cmake_minimum_required(VERSION 3.25)
# A Mac's own build. A cross build on a Mac takes its target from the toolchain
# file (cmake/llvm-linux.cmake, STXlib's cmake/macos-from-linux.cmake).
if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Darwin" AND NOT STXMAC_ARCH AND NOT GUI_FORMS_LINUX_TARGET)
    set(CMAKE_OSX_DEPLOYMENT_TARGET 14.0 CACHE STRING "Minimum supported macOS")
    set(CMAKE_OSX_ARCHITECTURES arm64 CACHE STRING "Supported Apple architecture")
    if(NOT CMAKE_OSX_ARCHITECTURES STREQUAL "arm64")
        message(FATAL_ERROR "GUI.Forms supports Apple silicon arm64 only")
    endif()
endif()
project(GUIForms VERSION 1.0.6 LANGUAGES C CXX)
# Haiku declares its BSD and GNU extensions only under _DEFAULT_SOURCE,
# which _GNU_SOURCE implies (bsd/features.h).
if(CMAKE_SYSTEM_NAME STREQUAL "Haiku")
    add_compile_definitions(_GNU_SOURCE)
endif()
# The compilation database: tools/api_reference.py --build compiles the
# public headers with one unit's flags from it, and the clang-tidy and STXC
# gates read it. On for a top-level tree unless it is turned off by name
# (-DCMAKE_EXPORT_COMPILE_COMMANDS=OFF): a normal variable, so it also holds
# where an older cache carries the entry empty (CMake writes
# CMAKE_EXPORT_COMPILE_COMMANDS:BOOL= on its first configure), which a
# default guarded by DEFINED would leave off.
if(PROJECT_IS_TOP_LEVEL AND (NOT DEFINED CMAKE_EXPORT_COMPILE_COMMANDS OR "${CMAKE_EXPORT_COMPILE_COMMANDS}" STREQUAL ""))
    set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
endif()

# The browser target's compiler is the pinned emsdk's clang
# (cmake/emscripten.cmake checks the release); every other target is LLVM 23.1.
if(EMSCRIPTEN)
    if(NOT DEFINED GUI_FORMS_EMSDK_VERSION)
        message(FATAL_ERROR "GUI.Forms' browser target requires cmake/emscripten.cmake as the toolchain file")
    endif()
elseif(NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang" OR
       NOT CMAKE_CXX_COMPILER_VERSION MATCHES "^23\\.1\\.")
    message(FATAL_ERROR "GUI.Forms requires LLVM 23.1.x; use cmake/llvm.cmake")
endif()
# macOS and Linux link with lld of the compiler's release, by path
# (cmake/llvm.cmake; owner, 2026-11-29); a configure whose links would run
# any other linker stops here, naming it. The toolchain file also runs this
# check as every project's CMAKE_PROJECT_INCLUDE; it runs once.
if(DEFINED GUI_FORMS_LLD)
    include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/llvm-check-linker.cmake")
endif()
# Linux builds against libc++ 23 (cmake/llvm.cmake), like macOS and
# Windows: a tree that would compile against libstdc++ is refused here
# rather than at the first library difference (owner decision, 2026-11-15).
# FreeBSD too: its base libc++ 21 over libcxxrt is refused (cmake/llvm-freebsd.cmake).
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" OR CMAKE_SYSTEM_NAME STREQUAL "FreeBSD")
    include(CheckCXXSourceCompiles)
    check_cxx_source_compiles([=[
#include <version>
#if !defined(_LIBCPP_VERSION) || _LIBCPP_VERSION < 230000 || _LIBCPP_VERSION >= 240000
#error "not libc++ 23"
#endif
int main() { return 0; }
]=] GUI_FORMS_LINUX_LIBCXX_22)
    if(NOT GUI_FORMS_LINUX_LIBCXX_22)
        # Not cached as a failure: the next configure checks again.
        unset(GUI_FORMS_LINUX_LIBCXX_22 CACHE)
        message(FATAL_ERROR "GUI.Forms on Linux builds against libc++ 23 and libc++abi, linked "
                            "statically: use cmake/llvm.cmake with GUI_FORMS_LLVM_RUNTIME naming "
                            "the static runtime template_harness/harness/build_linux_runtimes.py builds")
    endif()
endif()
# The browser target builds the library and its web host. The Gallery model,
# the tests and the form compiler run natively, and the Clang plugin passes load
# into the host's LLVM 23.1, not the emsdk's clang: off unless asked for.
if(EMSCRIPTEN)
    set(GUI_FORMS_BUILD_GALLERY_MODEL OFF CACHE BOOL "Build the Gallery model")
    set(GUI_FORMS_BUILD_FORM_COMPILER OFF CACHE BOOL "Build and install the form compiler")
    set(GUI_FORMS_LOCALIZABLE_PLUGIN OFF CACHE BOOL "Build the localizable-literal Clang plugin")
    set(GUI_FORMS_EFFECT_VERIFY OFF CACHE BOOL "Verify effect programs with the Clang plugin's effect pass")
endif()
# A FreeBSD build is always a cross build (cmake/llvm-freebsd.cmake), and a Linux
# build from a sysroot is one on any host (cmake/llvm-linux.cmake): the Clang
# plugin passes load into the build host's LLVM, so they are built for no target.
if(CMAKE_CROSSCOMPILING AND (CMAKE_SYSTEM_NAME STREQUAL "FreeBSD" OR CMAKE_SYSTEM_NAME STREQUAL "Linux"))
    set(GUI_FORMS_LOCALIZABLE_PLUGIN OFF CACHE BOOL "Build the localizable-literal Clang plugin")
    set(GUI_FORMS_EFFECT_VERIFY OFF CACHE BOOL "Verify effect programs with the Clang plugin's effect pass")
endif()
if(APPLE)
    # This build's only, like every warning option (cmake/Module.cmake).
    add_compile_options($<BUILD_INTERFACE:-Werror=unguarded-availability>
                        $<BUILD_INTERFACE:-Werror=unguarded-availability-new>)
endif()
if(WIN32)
    # NOMINMAX: the Windows SDK's minwindef.h defines min and max as macros
    # unless it is set, which breaks std::min and std::max after <windows.h>
    # (MinGW-w64's headers define them for C only).
    add_compile_definitions(_WIN32_WINNT=0x0A00 WINVER=0x0A00 NOMINMAX)
endif()
# The Windows targets: MinGW-w64 (MINGW, a MinGW-w64 clang with
# cmake/llvm.cmake) or the MSVC target, x86_64-pc-windows-msvc, compiled by
# the same clang with its GNU command line (cmake/llvm-windows-msvc.cmake).
# CMake sets MSVC only for an MSVC-style command line (cl, clang-cl), so the
# MSVC target is recognised by the ABI the compiler simulates.
if(WIN32 AND NOT MINGW AND CMAKE_CXX_SIMULATE_ID STREQUAL "MSVC"
   AND CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "GNU")
    set(GUI_FORMS_WINDOWS_MSVC_TARGET ON)
else()
    set(GUI_FORMS_WINDOWS_MSVC_TARGET OFF)
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# The high-integrity configuration settles the options below before they are
# declared, and refuses a configure that contradicts it (cmake/HighIntegrity.cmake).
include(cmake/HighIntegrity.cmake)
# The static web build: one thread, windows in page elements, fixed memory
# (cmake/WebStatic.cmake).
include(cmake/WebStatic.cmake)
# The guest configuration (GUIForms::Guest, docs/user/guest-ui.md) settles its
# options the same way (cmake/Guest.cmake).
include(cmake/Guest.cmake)

# The tests live in malkuth-software/gui_forms_tests and build against the
# test cache this tree describes (cmake/TestCache.cmake, tools/test_cache.py).
include(cmake/TestCache.cmake)
# The build-time tools (generators and checks): a native build runs its own,
# a cross build those of a native build named by GUI_FORMS_HOST_TOOLS_DIR.
include(cmake/HostTools.cmake)
# The Gallery model (the control specimen catalogue: gui_forms_gallery_model).
# The tests read it (the schema export, anatomy coverage, the Gallery page,
# interaction and accessibility tests), so the test cache builds it, and the
# SDK installs it as the GalleryModel component by default (cp14 decision 1):
# the Gallery program and the other demonstrators live in
# malkuth-software/gui_forms_devkit and build against the installed SDK. A
# tree added with add_subdirectory builds it only when asked, and a cross
# build only with a host form compiler to generate its window
# (GUI_FORMS_HOST_TOOLS_DIR, cmake/HostTools.cmake).
if((PROJECT_IS_TOP_LEVEL OR GUI_FORMS_TEST_CACHE) AND (NOT CMAKE_CROSSCOMPILING OR GUI_FORMS_HOST_TOOLS_DIR))
    set(GUI_FORMS_GALLERY_MODEL_DEFAULT ON)
else()
    set(GUI_FORMS_GALLERY_MODEL_DEFAULT OFF)
endif()
option(GUI_FORMS_BUILD_GALLERY_MODEL "Build the Gallery model (the test cache and the SDK carry it)"
       ${GUI_FORMS_GALLERY_MODEL_DEFAULT})
option(GUI_FORMS_INSTALL_GALLERY_MODEL "Install the Gallery model as the GalleryModel package component"
       ${GUI_FORMS_BUILD_GALLERY_MODEL})
# Checked borrowed views (borrow sanitizer, gui_forms/borrow/borrowed_view/
# borrowed_view.hpp; owner rulings 2026-11-11): the sanitizer tree turns it
# on (tools/ci_build.py --sanitize). It changes the borrowed and lending
# types, so the whole program, consumers included, is built one way: the
# definition is public on gui_forms_core and every target here sees it.
option(GUI_FORMS_CHECKED_BORROWS "Check borrowed views against their owners (the sanitizer tree)" OFF)
# The span hole (roadmap item 12): ON makes a checked view's conversion to
# the plain std::span or std::string_view explicit, so it happens only at a
# boundary the code names (detail::unchecked_view). It changes nothing
# without GUI_FORMS_CHECKED_BORROWS.
option(GUI_FORMS_EXPLICIT_BORROW_CONVERSIONS
    "With checked borrows, convert a checked view to a plain one only explicitly" ON)
# The reference arithmetic (owner, 2026-11-16): ON compiles every first-party
# target with -ffp-contract=off and defines GUI_FORMS_REFERENCE_ARITHMETIC, so
# the raster, engine, material, theme-kernel and effect paths fuse no
# multiply-add and every CPU gives the same bytes. The reference and
# conformance builds turn it on: tools/ci_build.py (tools/toolkit_configure.py
# with tests: the native and sanitizer jobs), the engine gate, the pixel-hash
# tests and the cross-host comparisons. Deployment builds leave it OFF, so the
# compiler contracts as it would by default: the SDK, profiling, and the
# release programs job, which builds what ships and skips the tests labelled
# reference_arithmetic. See "Floating-point contraction" below.
option(GUI_FORMS_REFERENCE_ARITHMETIC
    "Reference arithmetic: no floating-point contraction in first-party code (reference and conformance builds)" OFF)
if(GUI_FORMS_CHECKED_BORROWS)
    add_compile_definitions(GUI_FORMS_CHECKED_BORROWS=1)
    if(GUI_FORMS_EXPLICIT_BORROW_CONVERSIONS)
        add_compile_definitions(GUI_FORMS_EXPLICIT_BORROW_CONVERSIONS=1)
    endif()
endif()

option(GUI_FORMS_BUILD_AUDIO "Build GUIForms::Audio: devices, streams, clips and the mixer over stxlib::audio" OFF)
option(GUI_FORMS_BUILD_AUDIO_LOOP_TRANSPORT "Build the development audio loop transport" OFF)
# gui_forms.a661 (cmake/A661.cmake): ARINC 661 definition files. Not in a
# high-integrity build.
option(GUI_FORMS_BUILD_A661 "Build the ARINC 661 definition-file library (GUIForms::A661)" ON)
option(GUI_FORMS_ENABLE_SKIA "Build the private CPU-only Skia adapter" ON)
option(GUI_FORMS_ENABLE_MACOS_HOST "Build the native AppKit host" ${APPLE})
option(GUI_FORMS_ENABLE_WINDOWS_HOST "Build the native Win32 host" ${WIN32})
option(GUI_FORMS_WINDOWS_TRANSACTIONAL_DIB
       "Enable bounded transactional DIB frames in the Windows development host" OFF)
# The automation and MCP (notes:planning/studies/MCP_AUTOMATION_STUDY.md,
# rulings 3 and 17): GUI_FORMS_MCP builds the capability, on by default; a
# launch with --mcp-shared or --mcp-fcfs (or GUI_FORMS_MCP=shared|fcfs) or
# --mcp-script turns it on for that run; without one the program has no MCP. The transport needs STXlib's stx_mcp (the stxlib::mcp target); with
# GUI_FORMS_MCP on and no such target the configure fails. The test controls
# (suspend_input) are on in the debug and test presets only. The Windows
# WM_COPYDATA channel and the X11 --automation flag that came before are
# retired. The browser build has it off by default (owner ruling, web I/O
# study, 2026-12-06): a page has no process for an agent to attach to, so
# the attach server is not compiled into the wasm.
if(EMSCRIPTEN)
    set(_gf_mcp_default OFF)
else()
    set(_gf_mcp_default ON)
endif()
option(GUI_FORMS_MCP "Build the automation and MCP capability (turned on per launch with --mcp-shared or --mcp-fcfs)"
       ${_gf_mcp_default})
# A Debug build has them by default; a Release build (every shipped program)
# only when asked, as the test-cache job of the test configuration does.
set(_gf_mcp_test_controls_default OFF)
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(_gf_mcp_test_controls_default ON)
endif()
option(GUI_FORMS_MCP_TEST_CONTROLS "Build the automation's test controls (suspend_input)" ${_gf_mcp_test_controls_default})
# macOS before 26 publishes no window corner radius: the AppKit host may
# read it through a private getter (-[NSWindow _effectiveCornerRadius],
# looked up at run time, never linked, never written). A sandboxed or App
# Store build turns this off; its corners are then reported only from
# macOS 26's public layout regions, or as unknown (drawn square).
option(GUI_FORMS_MACOS_PRIVATE_CORNER_RADIUS "Read a macOS window's corner radius through AppKit's private getter where no public source reports it" ON)
option(GUI_FORMS_ENABLE_LINUX_HOST "Build the native X11 host with the private CPU renderer (Linux, FreeBSD)" OFF)
# The framebuffer host (src/host/framebuffer; docs/user/running-on-a-framebuffer.md):
# GUI.Forms' window manager on STXlib's display surface, /dev/fb0 with the
# virtual terminal and evdev input, on Linux and FreeBSD. With the X11 host
# it joins that Application, chosen at run time (GUI_FORMS_HOST=framebuffer);
# alone, it is the Application's only host.
option(GUI_FORMS_ENABLE_FRAMEBUFFER_HOST
       "Build the framebuffer host (Linux, FreeBSD): the framebuffer, virtual terminal and evdev through STXlib" OFF)
# The browser host (owner decisions, 2026-11-15): Emscripten only, through
# cmake/emscripten.cmake; WebGL2 is its present backend and nothing else.
option(GUI_FORMS_ENABLE_WEB_HOST "Build the browser host (Emscripten) with the private CPU renderer" ${EMSCRIPTEN})
# ADR-004: the Skia painter, the C drawing API and the Win32 host all draw
# text with the shared text engine (gui_forms_text_engine), which reads
# fonts, shapes, measures and draws with STXlib and is always built.
option(GUI_FORMS_WARNINGS_AS_ERRORS "Fail the build on any compiler warning in the library and its programs (tools/ci_build.py turns it on)" OFF)
# Stage FD5: the program that generates a form document's C++ header; the SDK
# installs it. A cross build generates with the host's form compiler
# (cmake/HostTools.cmake) and builds the target's only when asked.
if(CMAKE_CROSSCOMPILING)
    set(GUI_FORMS_FORM_COMPILER_DEFAULT OFF)
else()
    set(GUI_FORMS_FORM_COMPILER_DEFAULT ON)
endif()
option(GUI_FORMS_BUILD_FORM_COMPILER "Build and install the form compiler" ${GUI_FORMS_FORM_COMPILER_DEFAULT})
# MCP G6: generated forms register their documents and bound members for
# the automation's forms tools (export, validate, apply, revert). Off: a
# program carries no form document.
option(GUI_FORMS_FORM_EXPORT "Generated forms register their documents for the automation's forms tools" OFF)
option(GUI_FORMS_BUILD_PREPARED_TEXT "Build the development prepared-text service" OFF)
option(GUI_FORMS_BUILD_TEXT_MASKS "Build the development logical text-mask service" OFF)
option(GUI_FORMS_TEXT_LAYOUT_DIAGNOSTICS "Instrument private text shaping phases" OFF)
option(GUI_FORMS_TEXT_LAYOUT_GEOMETRY_TRACE "Record private run directions for geometry comparison" OFF)

# The stx package's third-party builds set THREADS_PREFER_PTHREAD_FLAG and
# cache that -pthread works (HarfBuzz did, until 2026-11-16). Without the
# same preference here, a tree's first configure
# gave Threads::Threads -lpthread and every later configure -pthread, so the
# compile commands of every target using threads changed on reconfigure:
# fresh trees (every CI job) and reconfigured ones never shared an object,
# and CI's second configure of the native tree recompiled what it built.
# Prefer the flag from the first configure on.
set(THREADS_PREFER_PTHREAD_FLAG ON)
find_package(Threads REQUIRED)
include(GNUInstallDirs)
include(cmake/LocalizablePlugin.cmake)

# Windows: every executable and DLL this project builds links its C++
# runtime statically, so no build output or program package imports a
# runtime DLL. GUI.Forms 1.0 ships x86_64-pc-windows-msvc on STXlib's own
# runtime (owner, 2026-11-24; cmake/llvm-windows-msvc-own.cmake): libc++
# and STXlib's startup, C++ runtime and C library are linked in, so no
# image imports ucrtbase.dll or an api-ms-win-crt-* forwarder. A MinGW-w64
# build (MINGW, below) still links the LLVM runtimes, winpthreads and the
# MinGW-w64 CRT statically and never a GCC runtime (libgcc_s, libstdc++).
# A program is one module (owner, 2026-11-15: every independently delivered
# program holds exactly one copy of any routine): the C++ libraries are static
# archives linked into it, so it holds one copy of the runtimes; the C ABI
# library (cmake/CAbi.cmake) is one module of its own for C and C# programs.
# gui_forms_devkit's programs/tools/package_programs.py rejects a package that
# imports a Microsoft, GCC or LLVM runtime DLL, or any DLL but the system's.
if(MINGW)
    add_link_options(-static)
endif()
# Function tracing (stxlib/tracing.hpp): with a compiler that has it and an
# STXlib built with the trace runtime, every C++ function of 32 instructions
# or more, or with a loop, tests one word as it begins and as it leaves, and
# records both while GUI_FORMS_TRACE=1. The targets defined from here on are
# traced at the end of this file, each with the runtime linked
# (cmake/FunctionTrace.cmake); the ones defined so far are not.
option(GUI_FORMS_FUNCTION_TRACE "Build GUI.Forms' functions so that a run can trace them" ON)
include(cmake/FunctionTrace.cmake)
gui_forms_directory_targets("${CMAKE_CURRENT_SOURCE_DIR}" _gf_untraced_targets)
# Linker pruning for Release programs and the C ABI library, the modules
# that ship (one module each, above). Every function and datum gets its own
# section (ELF and PE; Mach-O's subsections need no flag), and each linked
# module drops the sections nothing reaches from its entry or exports:
# --gc-sections on ELF and PE, -dead_strip on Mach-O. Sections the
# localizable-literal plugin and the effect pass write (.gfloc) are not COMDAT
# and are always kept; the code that remains is unchanged. Identical-code
# folding is left off: it would merge functions whose addresses the code may
# compare, and it saved nothing measurable here. Stripping is the packaging
# step's (gui_forms_devkit's programs/tools/package_programs.py strips every shipped binary).
if(NOT MSVC AND NOT EMSCRIPTEN)
    if(NOT APPLE)
        add_compile_options($<$<CONFIG:Release>:-ffunction-sections> $<$<CONFIG:Release>:-fdata-sections>)
    endif()
    set(_gf_linked_module "$<OR:$<STREQUAL:$<TARGET_PROPERTY:TYPE>,SHARED_LIBRARY>,$<STREQUAL:$<TARGET_PROPERTY:TYPE>,MODULE_LIBRARY>,$<STREQUAL:$<TARGET_PROPERTY:TYPE>,EXECUTABLE>>")
    if(APPLE)
        # ld64.lld's spelling is Apple's. (-no_warn_duplicate_libraries, which
        # quieted ld-prime at each static library CMake repeats for a
        # dependency cycle, is gone with Apple's linker: ld64.lld does not
        # warn there.)
        add_link_options($<$<AND:$<CONFIG:Release>,${_gf_linked_module}>:LINKER:-dead_strip>)
    elseif(GUI_FORMS_WINDOWS_MSVC_TARGET)
        # lld-link's spelling: /OPT:REF drops unreferenced sections, and
        # /OPT:NOICF keeps identical-code folding off, as above.
        add_link_options($<$<AND:$<CONFIG:Release>,${_gf_linked_module}>:LINKER:/OPT:REF>
                         $<$<AND:$<CONFIG:Release>,${_gf_linked_module}>:LINKER:/OPT:NOICF>)
    else()
        add_link_options($<$<AND:$<CONFIG:Release>,${_gf_linked_module}>:LINKER:--gc-sections>)
    endif()
    unset(_gf_linked_module)
endif()
# Link-time optimisation is a program's own choice for its final release
# build, off by default (owner, 2026-11-29). The SDK and the build-<sha>
# caches that consumers link carry plain machine code: with ThinLTO their
# archives held LLVM bitcode, and every consumer redid the code generation
# of the whole toolkit at each link (about 150 s a program for SwiftEdit on
# Windows). A program that wants LTO across the toolkit builds GUI.Forms
# from source with GUI_FORMS_LTO=ON beside its own build, with this
# toolchain. Every platform's pinned linker is now lld of the compiler's
# release (lld-link on Windows; ld64.lld and ld.lld, cmake/llvm.cmake),
# which reads LLVM 23's bitcode, so the option works on all three; the
# high-integrity configuration turns it on (cmake/HighIntegrity.cmake).
# Elsewhere (the browser target) it does nothing.
option(GUI_FORMS_LTO "Link Release builds with ThinLTO (lld of the pinned LLVM on every platform); off for the SDK" OFF)
if(GUI_FORMS_LTO AND (MINGW OR GUI_FORMS_WINDOWS_MSVC_TARGET OR DEFINED GUI_FORMS_LLD))
    set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)
endif()
include(CMakePackageConfigHelpers)
# Everything from malkuth-software/stx at stx.lock's commit, as one built
# package this build links and never compiles (cmake/Stx.cmake,
# cmake/stx_package/): the stx libraries (stx_zlib, stx_png, STXlib, the
# rich-text library stx_rtf2md of
# notes:planning/stages/RT-rich-text/PLAN.md and, for audio builds, stx_vorbis);
# stx_skia, the CPU Skia derivative the Skia adapters draw with (without the
# adapters only its red/blue swap kernel, stx_skia::swizzle, with which the
# core, the controls and the hosts swap RGBA and BGRA rows). No third-party
# source is compiled (FreeType, the last, left on 2026-11-16). Imported targets' headers are
# system headers here. The package also carries STXlib at stx's stxlib.lock
# commit (stxlib::algorithms; the controls' row height index adapts its
# RowHeightIndex), so stx.lock is the only pin for both.
include(cmake/Stx.cmake)

if(GUI_FORMS_ENABLE_MACOS_HOST AND NOT APPLE)
    message(FATAL_ERROR "GUI_FORMS_ENABLE_MACOS_HOST requires Apple AppKit")
endif()

if(GUI_FORMS_ENABLE_WINDOWS_HOST AND NOT WIN32)
    message(FATAL_ERROR "GUI_FORMS_ENABLE_WINDOWS_HOST requires a Windows target")
endif()

if(GUI_FORMS_WINDOWS_TRANSACTIONAL_DIB AND NOT GUI_FORMS_ENABLE_WINDOWS_HOST)
    message(FATAL_ERROR "GUI_FORMS_WINDOWS_TRANSACTIONAL_DIB requires the Windows host")
endif()

if(GUI_FORMS_ENABLE_MACOS_HOST AND NOT GUI_FORMS_ENABLE_SKIA)
    message(FATAL_ERROR "The current macOS proving host requires the private Skia adapter")
endif()

# A static archive linked into each program (one module, above); position
# independent, since the C ABI library holds it too.
add_library(gui_forms_threading STATIC
    src/core/threading/worker.cpp)
add_library(GUIForms::Threading ALIAS gui_forms_threading)
set_target_properties(gui_forms_threading PROPERTIES
    EXPORT_NAME Threading OUTPUT_NAME gui_forms_threading POSITION_INDEPENDENT_CODE ON)
target_include_directories(gui_forms_threading PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_compile_features(gui_forms_threading PUBLIC cxx_std_20)
# Its pool and worker threads are STXlib's (stxlib::AtomicPool and
# stxlib::Thread, the standard augmentation), which end their STXlib thread
# records before they return (worker.cpp).
target_link_libraries(gui_forms_threading PRIVATE Threads::Threads stxlib::boundary stxlib::state)
# GUI_FORMS_THREADING_API (gui_forms/export/threading_export.hpp) marks the
# public declarations; in an archive it adds nothing on Windows, and default
# visibility on ELF and Mach-O, which the C ABI library's export list then
# keeps local. Inline functions are hidden.
set_target_properties(gui_forms_threading PROPERTIES VISIBILITY_INLINES_HIDDEN YES)
if(WIN32)
    target_compile_definitions(gui_forms_threading PUBLIC _WIN32_WINNT=0x0A00 WINVER=0x0A00)
    # MinGW's winpthread; the MSVC target has none, and STXlib's threads are
    # Win32 threads there.
    if(MINGW)
        target_link_libraries(gui_forms_threading PRIVATE winpthread)
    endif()
endif()

# The allocator of GUI.Forms' own code (include/gui_forms/allocation/
# library_memory/library_memory.hpp): the library seam over STXlib's
# allocator and the teardown reserve, in a small static archive of its own,
# so every GUI.Forms library that allocates through the seam links it
# without the engine (Core, Audio, and a program that opts in with
# gui_forms_use_library_allocator), and a program linking several of them
# holds one copy. Position independent, since the C ABI library holds it.
# Its declarations keep GUI_FORMS_API (gui_forms/export/
# application_export.hpp), which adds nothing to a static archive on
# Windows and default visibility on ELF and Mach-O, where the C ABI
# library's export list keeps them local.
add_library(gui_forms_memory STATIC
    src/core/allocation/library_memory/library_memory.cpp
    src/core/allocation/allocation_sites/allocation_sites.cpp
    src/core/threading/process_memory_scope.cpp)
add_library(GUIForms::Memory ALIAS gui_forms_memory)
# The post-start-up allocation measurement (STXC G2; include/gui_forms/
# allocation/allocation_sites/allocation_sites.hpp): a diagnostic build that
# records every library allocation's call site after initialization_finished
# and writes them, with the peak of live library bytes, at exit. The work
# list for strict forms and the size of the hardened fixed block.
option(GUI_FORMS_ALLOCATION_SITES "Record library allocation sites after start-up and report them at exit" OFF)
target_include_directories(gui_forms_memory PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
if(GUI_FORMS_ALLOCATION_SITES)
    target_compile_definitions(gui_forms_memory PRIVATE GUI_FORMS_ALLOCATION_SITES=1)
endif()
set_target_properties(gui_forms_memory PROPERTIES
    EXPORT_NAME Memory OUTPUT_NAME gui_forms_memory POSITION_INDEPENDENT_CODE ON VISIBILITY_INLINES_HIDDEN YES)
target_include_directories(gui_forms_memory PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_compile_features(gui_forms_memory PUBLIC cxx_std_20)
target_link_libraries(gui_forms_memory PRIVATE stxlib::boundary stxlib::state)


# The archives the Application library holds
# whole. They are linked into one module, a program or the C ABI library, so
# GUI_FORMS_API (gui_forms/export/application_export.hpp) adds nothing on
# Windows and default visibility elsewhere, which the C ABI library's export
# list keeps local. Inline functions are hidden: each image compiles its own
# copy, no first-party code compares the address of an inline function
# across images, and a static local of an inline function keeps default
# visibility (Clang's -fvisibility-inlines-hidden-static-local-var is not
# used). Hiding them keeps the many inline definitions out of the C ABI
# library's dynamic symbol table. Every archive is position independent: the C ABI
# library holds them.
function(gui_forms_application_archive target)
    set_target_properties(${target} PROPERTIES VISIBILITY_INLINES_HIDDEN YES POSITION_INDEPENDENT_CODE ON)
endfunction()

# The Application library: a static archive of the runtime's own sources,
# whose usage requirement links the engine's archives whole into the
# consumer (one module: a program, or the C ABI library). Whole, because a
# program reaches the controls and services through registries the archives
# fill at static initialisation, which an ordinary archive link would drop;
# the consumer's --gc-sections or -dead_strip (above) then removes what
# nothing reaches. `archives` are linked whole, `libraries` ordinarily after
# them (the text stack, the stx packages, the system's libraries). The
# whole-archive options name build-tree files, so they are BUILD_INTERFACE
# only: the installed Application is the merged archive
# cmake/ApplicationPackage.cmake writes.
function(gui_forms_application_library target)
    cmake_parse_arguments(PARSE_ARGV 1 _gf "" "" "ARCHIVES;LIBRARIES")
    gui_forms_application_archive(${target})
    gui_forms_application_add_archives(${target} ${_gf_ARCHIVES})
    target_link_libraries(${target} PUBLIC ${_gf_LIBRARIES})
endfunction()

# Adds archives to those `target` (the Application library) links whole into
# its consumer: the whole-archive options for each, and the archive again as
# an ordinary library for its own usage requirements (include directories,
# definitions, its dependencies) and the build order. A member already linked
# whole defines every symbol it could resolve, so the ordinary mention adds
# nothing. GUI_FORMS_APPLICATION_ARCHIVES lists them for the installed,
# merged archive (cmake/ApplicationPackage.cmake).
function(gui_forms_application_add_archives target)
    set(_gf_whole "")
    foreach(_gf_archive IN LISTS ARGN)
        if(APPLE)
            list(APPEND _gf_whole "LINKER:-force_load,$<TARGET_FILE:${_gf_archive}>")
        elseif(GUI_FORMS_WINDOWS_MSVC_TARGET)
            list(APPEND _gf_whole "LINKER:/WHOLEARCHIVE:$<TARGET_FILE:${_gf_archive}>")
        else()
            list(APPEND _gf_whole "$<TARGET_FILE:${_gf_archive}>")
        endif()
        target_link_libraries(${target} PUBLIC "$<BUILD_INTERFACE:${_gf_archive}>")
    endforeach()
    if(NOT APPLE AND NOT GUI_FORMS_WINDOWS_MSVC_TARGET)
        # SHELL: keeps each group whole: CMake removes repeated link options,
        # which would otherwise merge the --whole-archive of two groups.
        string(JOIN " " _gf_group ${_gf_whole})
        set(_gf_whole "SHELL:-Wl,--whole-archive ${_gf_group} -Wl,--no-whole-archive")
    endif()
    target_link_options(${target} INTERFACE "$<BUILD_INTERFACE:${_gf_whole}>")
    set_property(TARGET ${target} APPEND PROPERTY GUI_FORMS_APPLICATION_ARCHIVES ${ARGN})
endfunction()

# The bundled fallback faces (owner ruling 2026-11-11; slimmed 2026-11-16): the nine Noto faces
# and their OFL texts. Japanese and Korean are proper CJK subsets; Chinese, Arabic and the Indic
# scripts are minimal; Hebrew and emoji are the upstream files. tools/fallback_font_subsets.py
# cuts the subsets from the upstream files and documents each character set.
# With GUI_FORMS_INSTALL_FALLBACK_FONTS ON (the default) the embedded font pack carries the faces
# (cmake/FontPack.cmake) and their licences form their own install component, fallback_fonts;
# OFF leaves out both. The runtime works without them: they are optional faces, so text only
# they cover falls back as for any missing face, and bundled_font_diagnostics reports how many the
# pack holds.
#
# No face file is installed (font pack stage 4): the GUI.Forms runtime and GUI.Drawing's raster
# C API read every face from the pack compiled into Core. The install carries the faces' licences
# and the attribution (component fonts, and fallback_fonts for the Noto licences) in
# share/GUIForms/fonts, still GUIForms_FONT_DIR. gui_forms_install_bundled_fonts() is the one
# install rule the hosts use.
option(GUI_FORMS_INSTALL_FALLBACK_FONTS
       "Embed the bundled Noto fallback faces in the font pack and install their licences (install component fallback_fonts)" ON)
set(GUI_FORMS_FALLBACK_FONT_FILES
    NotoSansCJKjp-Subset.otf
    NotoSansCJKkr-Subset.otf
    NotoSansCJKsc-Minimal.otf
    NotoEmoji-Regular.ttf
    NotoSansArabic-Minimal.ttf
    NotoSansHebrew-Regular.ttf
    NotoSansDevanagari-Minimal.ttf
    NotoSansBengali-Minimal.ttf
    NotoSansGurmukhi-Minimal.ttf)
# Browser builds (owner ruling 2026-12-06: the fallback faces load on demand,
# not in the module): ON leaves the fallback faces out of the embedded pack.
# The program's site carries them as files under gui_forms/fonts/, the
# absolute paths of GUI_FORMS_ON_DEMAND_FONT_FILES (a global property), and
# the font set fetches each with fetch_page_file the first time text needs a
# character only it covers: coverage comes from the compiled tables, so no
# face is fetched before text asks for it, and a window whose text the
# interface faces cover fetches nothing.
option(GUI_FORMS_WEB_FALLBACK_FONTS_ON_DEMAND
       "Browser builds: the site carries the Noto fallback faces and the program fetches each when text first needs it" OFF)
if(GUI_FORMS_WEB_FALLBACK_FONTS_ON_DEMAND AND NOT EMSCRIPTEN)
    message(FATAL_ERROR "GUI_FORMS_WEB_FALLBACK_FONTS_ON_DEMAND is for browser builds")
endif()
if(GUI_FORMS_WEB_FALLBACK_FONTS_ON_DEMAND)
    set(_gf_on_demand_fonts "")
    foreach(_gf_face IN LISTS GUI_FORMS_FALLBACK_FONT_FILES)
        list(APPEND _gf_on_demand_fonts ${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/${_gf_face})
    endforeach()
    set_property(GLOBAL PROPERTY GUI_FORMS_ON_DEMAND_FONT_FILES ${_gf_on_demand_fonts})
endif()
set(GUI_FORMS_FALLBACK_FONT_NOTICES
    OFL-Noto.txt
    OFL-NotoSansCJKjp.txt
    OFL-NotoEmoji.txt)
# What an in-tree program's bundle or folder carries instead of face files: the licences of the
# faces the embedded pack holds and the attribution (macOS bundles in Contents/Resources/fonts,
# the Windows and X11 programs in fonts/ beside them; gui_forms_devkit's programs/tools/package_programs.py ships the same).
# The program reads the faces from the pack; a development build reads the checkout's
# assets/fonts directly (GUI_FORMS_DEVELOPMENT_FONT_DIRECTORY), never a copy.
set(GUI_FORMS_PROGRAM_FONT_NOTICES
    ${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/ATTRIBUTION.md
    ${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/LICENSE-PortsmouthRapids.txt
    ${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/OFL-Arimo.txt
    ${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/OFL-Carlito.txt
    ${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/OFL-Cousine.txt
    ${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/OFL-Selawik.txt
    ${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/OFL-Tinos.txt)
if(GUI_FORMS_INSTALL_FALLBACK_FONTS)
    foreach(_gf_name IN LISTS GUI_FORMS_FALLBACK_FONT_NOTICES)
        list(APPEND GUI_FORMS_PROGRAM_FONT_NOTICES ${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/${_gf_name})
    endforeach()
endif()
function(gui_forms_install_bundled_fonts)
    set(_gf_font_source ${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts)
    set(_gf_font_destination ${CMAKE_INSTALL_DATADIR}/GUIForms/fonts)
    set(_gf_excluded)
    set(_gf_fallback)
    foreach(_gf_name IN LISTS GUI_FORMS_FALLBACK_FONT_NOTICES)
        list(APPEND _gf_excluded PATTERN ${_gf_name} EXCLUDE)
        list(APPEND _gf_fallback ${_gf_font_source}/${_gf_name})
    endforeach()
    install(DIRECTORY ${_gf_font_source}/ DESTINATION ${_gf_font_destination}
            COMPONENT fonts FILES_MATCHING
            PATTERN "OFL-*.txt" PATTERN "LICENSE-*.txt" PATTERN "ATTRIBUTION.md" ${_gf_excluded})
    if(GUI_FORMS_INSTALL_FALLBACK_FONTS)
        install(FILES ${_gf_fallback} DESTINATION ${_gf_font_destination} COMPONENT fallback_fonts)
    endif()
endfunction()

# The runtime font set's manifest table (src/core/resources/fonts/bundled_font_set.cpp): one
# record per face of assets/fonts/bundled-fonts.sha256, with its size; regenerated when the
# manifest changes, and the build fails if a face is missing or does not match its digest.
set(GUI_FORMS_BUNDLED_FONT_MANIFEST ${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/bundled-fonts.sha256)
set(GUI_FORMS_BUNDLED_FONT_MANIFEST_RECORDS
    ${CMAKE_CURRENT_BINARY_DIR}/generated/bundled_fonts/bundled_font_manifest.inc)
add_custom_command(
    OUTPUT ${GUI_FORMS_BUNDLED_FONT_MANIFEST_RECORDS}
    COMMAND ${CMAKE_COMMAND}
        -DMANIFEST=${GUI_FORMS_BUNDLED_FONT_MANIFEST}
        -DFONT_DIRECTORY=${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts
        -DOUTPUT=${GUI_FORMS_BUNDLED_FONT_MANIFEST_RECORDS}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/generate_bundled_font_manifest.cmake
    DEPENDS
        ${GUI_FORMS_BUNDLED_FONT_MANIFEST}
        ${CMAKE_CURRENT_SOURCE_DIR}/cmake/generate_bundled_font_manifest.cmake
    COMMENT "Generating the bundled font manifest records"
    VERBATIM)
include(cmake/FontPack.cmake)

# The theme bakes (cmake/GUIFormsThemeBakes.cmake): the shipped light-plane
# stores (assets/light_planes, include/gui_forms/engine/light_planes/
# light_planes.hpp, shipped_light_plane_store) and the bundled theme images
# (assets/theme_bundles, src/core/resources/bundled_images/, a theme's
# url("bundle:<name>")). Not compiled into Core: a program whose windows are
# fixed at build time declares its themes (gui_forms_theme_bakes) and carries
# only the bakes they reach; every other program takes them all from
# gui_forms_theme_bakes_all, an archive Core names as an ordinary library, so
# its one member is linked only where no object of the program defines
# program_theme_bakes (src/core/resources/theme_bakes/theme_bakes.hpp).
include(cmake/GUIFormsThemeBakes.cmake)
_gui_forms_theme_bake_catalogue(_gf_bake_images _gf_bake_stores)
set(GUI_FORMS_THEME_BAKES_ALL_SOURCE ${CMAKE_CURRENT_BINARY_DIR}/generated/theme_bakes/all_theme_bakes.cpp)
_gui_forms_theme_bakes_command(${GUI_FORMS_THEME_BAKES_ALL_SOURCE} "every bake: no fixed declaration" 0
                               "${_gf_bake_images}" "${_gf_bake_stores}")
add_library(gui_forms_theme_bakes_all STATIC ${GUI_FORMS_THEME_BAKES_ALL_SOURCE})
target_compile_features(gui_forms_theme_bakes_all PRIVATE cxx_std_20)

# GUI.Forms application identity (cmake/GUIFormsApplicationIdentity.cmake):
# a program that declares one compiles its own program_application_identity;
# every other program takes the empty identity from this archive, which
# Core names as an ordinary library (as gui_forms_theme_bakes_all), so its
# one member is linked only where the program defines none.
add_library(gui_forms_application_identity_none STATIC
    src/core/resources/application_identity/application_identity_none.cpp)
target_compile_features(gui_forms_application_identity_none PRIVATE cxx_std_20)
target_include_directories(gui_forms_application_identity_none PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)

# The theme packages that ship with GUI.Forms (runtime themes, owner
# 2026-11-29): each built-in theme is a package directory in assets/themes
# (theme.json, floor.css, floor-dark.css where it has one, parts.css),
# compiled into Core as bytes and built through compile_theme_package, the
# path a program loading a theme from disk takes too
# (src/core/theme/familiar_themes/theme_packages.hpp). The packages are the
# directories found there (owner, 2026-12-16: the registry accumulates the
# themes from the directory): every folder holding a theme.json is
# embedded and registered, its id, title and order from its manifest, so
# adding or removing a folder is the whole change. CONFIGURE_DEPENDS
# re-runs the glob when a folder comes or goes.
file(GLOB _gf_theme_manifests CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/assets/themes/*/theme.json)
set(GUI_FORMS_THEME_PACKAGES)
foreach(_gf_manifest IN LISTS _gf_theme_manifests)
    get_filename_component(_gf_theme_directory ${_gf_manifest} DIRECTORY)
    get_filename_component(_gf_theme ${_gf_theme_directory} NAME)
    list(APPEND GUI_FORMS_THEME_PACKAGES ${_gf_theme})
endforeach()
list(SORT GUI_FORMS_THEME_PACKAGES)
# Keep the original C++ seed builder callable without listing its
# compatibility package as a current stock theme.
file(GLOB GUI_FORMS_THEME_PACKAGE_FILES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/assets/compatibility/candy/*)
foreach(_gf_theme IN LISTS GUI_FORMS_THEME_PACKAGES)
    file(GLOB _gf_theme_files CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/assets/themes/${_gf_theme}/*)
    list(APPEND GUI_FORMS_THEME_PACKAGE_FILES ${_gf_theme_files})
endforeach()
# The themes written in C++ register themselves the same way (owner,
# 2026-12-16): each is a file src/core/theme/built_in_themes/<id>.cpp
# defining built_in_theme_registration_<id as a C identifier>
# (src/core/theme/built_in_themes/code_theme_registration.hpp). The build
# collects the folder and writes the table of every registration, so writing
# the file is the whole change. A table, not a static initializer: Core is a
# static library, and the linker keeps no object nothing references.
file(GLOB GUI_FORMS_CODE_THEME_SOURCES CONFIGURE_DEPENDS
     ${CMAKE_CURRENT_SOURCE_DIR}/src/core/theme/built_in_themes/*.cpp)
list(SORT GUI_FORMS_CODE_THEME_SOURCES)
set(_gf_code_theme_externs "")
set(_gf_code_theme_rows "")
set(_gf_code_theme_count 0)
foreach(_gf_code_theme_source IN LISTS GUI_FORMS_CODE_THEME_SOURCES)
    get_filename_component(_gf_code_theme ${_gf_code_theme_source} NAME_WE)
    if(NOT _gf_code_theme MATCHES "^[a-z0-9][a-z0-9-]*$")
        message(FATAL_ERROR "A C++ theme's file is not named for its id: ${_gf_code_theme_source}")
    endif()
    string(MAKE_C_IDENTIFIER "${_gf_code_theme}" _gf_code_theme_identifier)
    string(APPEND _gf_code_theme_externs
           "extern const CodeThemeRegistration built_in_theme_registration_${_gf_code_theme_identifier};\n")
    string(APPEND _gf_code_theme_rows "    &built_in_theme_registration_${_gf_code_theme_identifier},\n")
    math(EXPR _gf_code_theme_count "${_gf_code_theme_count} + 1")
endforeach()
set(GUI_FORMS_CODE_THEME_RECORDS ${CMAKE_CURRENT_BINARY_DIR}/generated/theme_packages/code_themes.inc)
set(_gf_code_theme_content
    "// Generated from src/core/theme/built_in_themes by CMakeLists.txt; do not edit.\n")
string(APPEND _gf_code_theme_content "${_gf_code_theme_externs}")
string(APPEND _gf_code_theme_content
       "inline constexpr std::array<const CodeThemeRegistration*, ${_gf_code_theme_count}> code_theme_registrations{{\n")
string(APPEND _gf_code_theme_content "${_gf_code_theme_rows}}};\n")
set(_gf_code_theme_existing "")
if(EXISTS ${GUI_FORMS_CODE_THEME_RECORDS})
    file(READ ${GUI_FORMS_CODE_THEME_RECORDS} _gf_code_theme_existing)
endif()
if(NOT _gf_code_theme_existing STREQUAL _gf_code_theme_content)
    file(WRITE ${GUI_FORMS_CODE_THEME_RECORDS} "${_gf_code_theme_content}")
endif()
set(GUI_FORMS_THEME_PACKAGE_RECORDS ${CMAKE_CURRENT_BINARY_DIR}/generated/theme_packages/theme_packages.inc)
string(REPLACE ";" "|" _gf_theme_names "${GUI_FORMS_THEME_PACKAGES}")
add_custom_command(
    OUTPUT ${GUI_FORMS_THEME_PACKAGE_RECORDS}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/generated/theme_packages
    COMMAND ${CMAKE_COMMAND}
        -DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}/assets/themes
        "-DTHEMES=${_gf_theme_names}"
        "-DCOMPATIBILITY=${CMAKE_CURRENT_SOURCE_DIR}/assets/compatibility/candy"
        -DOUTPUT=${GUI_FORMS_THEME_PACKAGE_RECORDS}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_theme_packages.cmake
    DEPENDS ${GUI_FORMS_THEME_PACKAGE_FILES} ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_theme_packages.cmake
    COMMENT "Embedding the built-in theme packages"
    VERBATIM)

# The stock icon pack (src/core/resources/stock_icons/stock_icon_records.hpp):
# gui_forms_stock_icon_generator (tools/stock_icon_generator/) reads the
# committed Heroicons SVG files, assets/icons/heroicons/
# (assets/icons/heroicons/PROVENANCE.md), with stx_svg into one stx_svg pack,
# written as stock_icon_data.inc in the build tree and regenerated when an SVG
# file or the generator changes. A cross build runs the host's generator
# (cmake/HostTools.cmake) and compiles none.
if(GUI_FORMS_USE_HOST_TOOLS)
    gui_forms_host_tool_for(_gf_stock_icon_generator gui_forms_stock_icon_generator)
else()
    add_executable(gui_forms_stock_icon_generator tools/stock_icon_generator/stock_icon_generator.cpp)
    target_compile_features(gui_forms_stock_icon_generator PRIVATE cxx_std_20)
    # It reads the SVG folders with stx_svg and writes its output through
    # STXlib's files (the shield).
    target_link_libraries(gui_forms_stock_icon_generator PRIVATE stx_svg::stx_svg stxlib::boundary stxlib::state)
    # The lifetimebound marks its shared headers carry (memory gaps).
    target_include_directories(gui_forms_stock_icon_generator PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    # A target name in COMMAND and DEPENDS runs its file and orders the build.
    set(_gf_stock_icon_generator gui_forms_stock_icon_generator)
endif()
set(GUI_FORMS_STOCK_ICON_SOURCE ${CMAKE_CURRENT_SOURCE_DIR}/assets/icons/heroicons)
file(GLOB GUI_FORMS_STOCK_ICON_SVGS CONFIGURE_DEPENDS
    ${GUI_FORMS_STOCK_ICON_SOURCE}/24/outline/*.svg
    ${GUI_FORMS_STOCK_ICON_SOURCE}/24/solid/*.svg
    ${GUI_FORMS_STOCK_ICON_SOURCE}/20/solid/*.svg
    ${GUI_FORMS_STOCK_ICON_SOURCE}/16/solid/*.svg)
set(GUI_FORMS_STOCK_ICON_RECORDS ${CMAKE_CURRENT_BINARY_DIR}/generated/stock_icons/stock_icon_data.inc)
add_custom_command(
    OUTPUT ${GUI_FORMS_STOCK_ICON_RECORDS}
    COMMAND ${_gf_stock_icon_generator}
        --source ${GUI_FORMS_STOCK_ICON_SOURCE}
        --output ${GUI_FORMS_STOCK_ICON_RECORDS}
    DEPENDS
        ${GUI_FORMS_STOCK_ICON_SVGS}
        ${_gf_stock_icon_generator}
    COMMENT "Packing the Heroicons SVG files into the stock icon pack"
    VERBATIM)

add_library(gui_forms_core STATIC
    src/core/application/application.cpp
    src/core/application/function_trace.cpp
    src/core/diagnostics/function_trace/function_trace_summary.cpp
    src/core/application/host_start.cpp
    src/core/host/session/session_directory.cpp
    src/core/host/session/model_dialogs.cpp
    src/core/build_profile/build_profile.cpp
    src/core/application/native_popup.cpp
    src/core/application/transient_window.cpp
    src/core/application/splashscreen.cpp
    src/core/window/native_popup/native_popup_window.cpp
    src/core/window/native_popup/popup_standby.cpp
    src/core/window/native_popup/popup_lift.cpp
    src/core/application/window_frame_drag.cpp
    src/core/application/workspace_transaction.cpp
    src/core/animation/animation_timeline/animation_timeline.cpp
    src/core/animation/animation_timer/animation_timer.cpp
    src/core/animation/frame_publication/frame_publication.cpp
    src/core/binding/collection_cell/collection_cell.cpp
    src/core/binding/property_type/property_type.cpp
    src/core/binding/value/binding_value.cpp
    src/core/binding/property_table/property_table.cpp
    src/core/binding/property_spec/property_spec.cpp
    src/core/binding/number_format/number_format.cpp
    src/core/binding/value/property_collection_value/property_collection_value.cpp
    src/core/binding/value/property_object_value/property_object_value.cpp
    src/core/binding/currency_manager/currency_manager.cpp
    src/core/binding/binding_schema/binding_schema.cpp
    src/core/binding/binding_provider/binding_provider.cpp
    src/core/binding/binding_table/binding_table.cpp
    src/core/binding/binding_view/binding_order_tree.cpp
    src/core/binding/binding_view/binding_view.cpp
    src/core/binding/binding_source/binding_source.cpp
    src/core/binding/binding/binding.cpp
    src/core/binding/control_bindings_collection/control_bindings_collection.cpp
    src/core/binding/property_link/property_link.cpp
    src/core/binding/form_binding/form_binding.cpp
    src/core/binding/binding_context/binding_context.cpp
    src/core/types/damage_region/damage_region.cpp
    src/core/types/painter/painter.cpp
    src/core/types/painter/painter_marks.cpp
    src/core/types/paint_marks/paint_marks.cpp
    src/core/types/paint_path/paint_path.cpp
    src/core/scene/spatial_index/spatial_index.cpp
    src/core/scene/scene_view/scene_view.cpp
    src/core/types/paint_recipes/paint_recipes.cpp
    src/core/types/rect/rect.cpp
    src/core/types/string/string.cpp
    src/core/types/linear_light/linear_light.cpp
    # The shaded-triangle raster GUI.Drawing's fill_triangles and the graphics
    # engine's meshes share (one copy; gui_drawing_skia links Core).
    src/core/raster/shaded_triangles/shaded_triangles.cpp
    src/core/types/published_checking/published_checking.cpp
    src/core/types/item_pieces/item_pieces.cpp
    src/core/theme/theme/theme.cpp
    src/core/theme/contrast/theme_contrast.cpp
    src/core/theme/dark_variant/dark_variant.cpp
    src/core/theme/familiar_themes/familiar_themes.cpp
    src/core/theme/familiar_themes/theme_packages.cpp
    src/core/theme/familiar_themes/perceptual_sheets.cpp
    src/core/theme/perception/perception.cpp
    src/core/theme/perception/theme_depth.cpp
    src/core/theme/state_layers/state_layers.cpp
    src/core/theme/gui_forms_theme/gui_forms_theme.cpp
    src/core/theme/stock_anatomies/stock_anatomies.cpp
    src/core/theme/theme_overrides/theme_overrides.cpp
    src/core/engine/canvas_look/canvas_look.cpp
    src/core/theme/theme_compiler/theme_compile_values.cpp
    src/core/engine/part_painting/part_painting.cpp
    src/core/control/theme_calls/theme_calls.cpp
    src/core/theme/owner_draw/owner_draw.cpp
    src/core/types/engine_types/engine_types.cpp
    src/core/theme/authored_gradient/authored_gradient.cpp
    src/core/theme/engine_expression/engine_expression.cpp
    src/core/engine/primitive_registry/primitive_registry.cpp
    src/core/engine/control_declarations/control_declarations.cpp
    src/core/engine/feature_samples/engine_feature_samples.cpp
    src/core/engine/primitives/bulge/bulge_primitives.cpp
    src/core/engine/primitives/relief/relief_primitives.cpp
    src/core/engine/primitives/material/material_image.cpp
    src/core/engine/primitives/material/image_variant.cpp
    src/core/engine/primitives/material/material_primitive.cpp
    src/core/engine/primitives/material/material_raster.cpp
    src/core/engine/primitives/material/overlay_shadow_primitive.cpp
    src/core/engine/primitives/finish/finish_kernel.cpp
    src/core/engine/primitives/finish/finish_world.cpp
    src/core/engine/light_planes/light_planes.cpp
    src/core/resources/bundled_images/bundled_images.cpp
    src/core/resources/theme_bakes/theme_bakes.cpp
    src/core/theme/theme_bake/theme_bake.cpp
    src/core/theme/theme_bake/inline_style_bake.cpp
    src/core/theme/theme_bake/program_theme_bake.cpp
    src/core/resources/application_identity/application_identity.cpp
    src/core/resources/page_files/content_arrival.cpp
    src/core/resources/page_files/page_files.cpp
    ${GUI_FORMS_THEME_PACKAGE_RECORDS}
    ${GUI_FORMS_CODE_THEME_RECORDS}
    ${GUI_FORMS_CODE_THEME_SOURCES}
    src/core/engine/primitives/procedural/procedural_pattern.cpp
    src/core/engine/primitives/light/sheen_primitive.cpp
    src/core/engine/primitives/light/glass_primitive.cpp
    src/core/engine/primitives/light/light_map_primitive.cpp
    src/core/engine/primitives/lcd/lcd_primitives.cpp
    src/core/engine/primitives/lcd/lcd_stack.cpp
    src/core/engine/lcd/lcd_film.cpp
    src/core/engine/lcd/lcd_ink_coverage.cpp
    src/core/engine/part_generator/part_generator.cpp
    src/core/surface_root/backplane/backplane_composite.cpp
    src/core/surface_root/backdrop/surface_root_backdrop_grant.cpp
    src/core/presentation/backdrop/backdrop_chain.cpp
    src/core/window/band/window_band.cpp
    src/core/surface_root/band/surface_root_band.cpp
    src/core/surface_root/draw_trace/surface_root_draw_trace.cpp
    src/core/surface_root/focus_ring/surface_root_focus_ring.cpp
    src/core/presentation/band/window_band_names.cpp
    src/core/window/model_sign/model_veil.cpp
    src/core/surface_root/model_sign/surface_root_model_veil.cpp
    src/core/window/chrome/window_chrome.cpp
    src/core/surface_root/backplane/window_backplane.cpp
    src/core/engine/primitives/kernel/box_blur.cpp
    src/core/engine/primitives/kernel/pixel_kernel.cpp
    src/core/engine/primitives/kernel/dither.cpp
    src/core/engine/part_shape/part_shape.cpp
    src/core/engine/part_table/engine_part_table.cpp
    src/core/engine/part_table/slice_assembly.cpp
    src/core/types/part_raster/part_raster.cpp
    src/core/engine/theme_engine/theme_engine.cpp
    src/core/engine/theme_rules/theme_rules.cpp
    src/core/engine/theme_compiler/theme_compiler.cpp
    src/core/engine/theme_compiler/theme_compiler_seam.cpp
    src/core/engine/theme_recipes/theme_recipes.cpp
    src/core/theme/theme_rules/theme_rules_values.cpp
    src/core/engine/theme_rules/rule_match_index.cpp
    src/core/engine/style_rows/style_rows.cpp
    src/core/resolver/style_place.cpp
    src/core/resolver/kept_resolutions.cpp
    src/core/resolver/theme_resolution.cpp
    src/core/resolver/part_plan.cpp
    src/core/resolver/resolved_product.cpp
    src/core/resolver/style_values.cpp
    src/core/resolver/item_content_text.cpp
    src/core/theme/theme_rules/colour_roles.cpp
    src/core/engine/theme_rules/built_in_rules.cpp
    src/core/engine/motion_value/motion_value.cpp
    src/core/engine/motion_clock/motion_clock.cpp
    src/core/failure/fail_fast.cpp
    src/core/failure/failure_snapshot.cpp
    src/core/borrow/borrowed_view/borrowed_view.cpp
    src/core/drag_engine/drag_engine.cpp
    src/core/drag_engine/drag_tracker.cpp
    src/core/drag_engine/scrub_gesture.cpp
    src/core/engine/effect_canvas/effect_canvas.cpp
    src/core/engine/effect_registry/effect_registry.cpp
    src/core/surface_material/colour_matrix/colour_matrix.cpp
    src/core/surface_material/material_fill_layer/material_fill_layer.cpp
    src/core/surface_material/paint_group_effect/paint_group_effect.cpp
    src/core/surface_material/presets/material_presets.cpp
    src/core/surface_material/types/surface_material_types.cpp
    src/core/text/markdown/markdown.cpp
    src/core/help/help_records/help_records.cpp
    src/core/help/help_contents/help_contents.cpp
    src/core/help/helpbook_section/helpbook_section.cpp
    src/core/help/help_index/help_index.cpp
    src/core/help/help_page/help_page.cpp
    src/core/text/markdown/rtf_conversion.cpp
    src/core/text/text_store/text_store.cpp
    src/core/text/prepared/prepared_storage.cpp
    src/core/text/composite/text_composite.cpp
    src/core/text/composite/clip_mask.cpp
    src/core/text/localizable/localizable.cpp
    src/core/text/locale_file/locale_file.cpp
    src/core/text/messages/messages.cpp
    src/core/text/paragraph_layout/paragraph_layout.cpp
    src/core/document_view/document_view_state.cpp
    src/core/pages/page_set/page_set.cpp
    src/core/events/key_commands/key_commands.cpp
    src/core/events/key_events/key_events.cpp
    src/core/text_shaping/validation/text_shaping_validation.cpp
    src/core/text/unicode/unicode_grapheme.cpp
    src/core/typography/resolution/typography_resolution.cpp
    src/core/layout/types/layout_types.cpp
    src/core/layout/style/layout_style.cpp
    src/core/layout/style_reader/layout_style_reader.cpp
    src/core/layout/flex_solver/flex_solver.cpp
    src/core/layout/grid_solver/grid_solver.cpp
    src/core/layout/grid_span/grid_span.cpp
    src/core/layout/geometry/geometry.cpp
    src/core/layout/geometry/geometry_anatomy.cpp
    src/core/layout/radial_layout/radial_layout.cpp
    src/core/layout/block_flow_solver/block_flow_solver.cpp
    src/core/layout/positioning/positioning.cpp
    src/core/layout/diagnostics/layout_diagnostics.cpp
    src/core/layout/diagnostics/pointer_motion_probe.cpp
    src/core/layout/viewport_fit/viewport_fit.cpp
    src/core/types/scale_frame/scale_frame.cpp
    src/core/types/dirty_bitset/dirty_bitset.cpp
    src/core/diagnostics/shadow_frames/shadow_frames.cpp
    src/core/diagnostics/blend_study/blend_study.cpp
    src/core/diagnostics/blend_study/count_display_blend.cpp
    src/core/diagnostics/invalidation_overlay/invalidation_overlay.cpp
    src/core/metrics/metrics/metrics.cpp
    src/core/metrics/snapshot/metrics_snapshot.cpp
    src/core/visual_inspection/snapshot/visual_inspection_snapshot.cpp
    src/core/model_inspection/model_inspection.cpp
    src/core/surface_root/inspection/window_visual_inspection.cpp
    src/core/surface_root/viewport/window_viewport.cpp
    src/core/allocation/statistics/allocation_statistics.cpp
    src/core/resources/image_registry/image_registry.cpp
    src/core/resources/stock_icons/stock_icons.cpp
    ${GUI_FORMS_STOCK_ICON_RECORDS}
    src/core/resources/stock_icons/stock_icon_raster.cpp
    src/core/resources/stock_icons/stock_icon_cache.cpp
    src/core/resources/vector_drawing/vector_drawing.cpp
    src/core/resources/vector_drawing/vector_raster.cpp
    src/core/resources/vector_drawing/vector_stroker.cpp
    src/core/resources/image_atlas/image_atlas.cpp
    src/core/resources/application_resources/application_resources.cpp
    src/core/resources/user_themes/theme_files.cpp
    src/core/resources/user_themes/user_themes.cpp
    src/core/resources/integrity/sha256.cpp
    src/core/resources/fonts/bundled_font_set.cpp
    src/core/resources/fonts/core_font_start.cpp
    src/core/resources/fonts/bundled_font_pack.cpp
    ${GUI_FORMS_FONT_PACK_RECORDS}
    src/core/resources/fonts/app_font_registry.cpp
    src/core/resources/fonts/app_font_validation.cpp
    src/core/resources/fonts/font_family_stacks.cpp
    src/core/resources/fonts/program_typefaces.cpp
    ${GUI_FORMS_BUNDLED_FONT_MANIFEST_RECORDS}
    src/core/live_surface/buffer/live_surface_buffer.cpp
    src/core/live_surface/frame/live_surface_frame.cpp
    src/core/live_surface/pacer/live_surface_pacer.cpp
    src/core/live_surface/surface/live_surface.cpp
    src/core/live_surface/wake_connection/live_surface_wake_connection.cpp
    src/core/live_surface/write_lease/live_surface_write_lease.cpp
    src/core/content/channel/content_channel.cpp
    src/core/content/frame_sink/content_frame_sink.cpp
    src/core/content/editing/content_text_layout.cpp
    src/core/content/execution/content_execution.cpp
    src/core/content/operation/content_worker.cpp
    src/core/content/types/content_types.cpp
    src/core/content/watchdog/content_watchdog.cpp
    src/core/semantics/contracts/semantic_contracts.cpp
    src/core/semantics/guidelines/window_guidelines.cpp
    src/core/semantics/relations/semantic_relations.cpp
    src/core/semantics/snapshot/semantic_snapshot.cpp
    src/core/semantics/types/semantic_types.cpp
    src/core/anatomy/types/anatomy_types.cpp
    src/core/schema/types/schema_types.cpp
    src/core/xml/types/xml_types.cpp
    src/core/xml/xml_characters/xml_characters.cpp
    src/core/xml/xml_document/xml_document.cpp
    src/core/xml/xml_reader/xml_reader.cpp
    src/core/xml/xml_writer/xml_writer.cpp
    src/core/theme_language/source_text/theme_source_text.cpp
    src/core/theme_language/diagnostics/theme_diagnostics.cpp
    src/core/theme_language/number/theme_number.cpp
    src/core/theme_language/tokenizer/theme_tokenizer.cpp
    src/core/theme_language/syntax_tree/theme_syntax_tree.cpp
    src/core/theme_language/syntax_tree/theme_sheet_parser.cpp
    src/core/form_language/form_xml/form_xml.cpp
    src/core/form_language/form_model/form_model.cpp
    src/core/form_language/form_model/form_geometry.cpp
    src/core/control_language/control_expression/control_expression.cpp
    src/core/control_language/control_model/control_model.cpp
    src/core/control_language/control_lock/control_lock.cpp
    src/core/control_language/composite_definition/composite_definition.cpp
    src/core/control_language/control_generator/control_generator.cpp
    src/core/form_language/form_loader/form_loader.cpp
    src/core/form_language/form_loader/form_window_loader.cpp
    src/core/form_language/form_fixture/form_fixture.cpp
    src/core/form_language/settings_schema/settings_schema.cpp
    src/core/form_language/form_editor/form_editor.cpp
    src/core/form_language/form_export/form_export.cpp
    src/core/form_language/form_generator/form_generator.cpp
    src/core/form_language/form_schema_export/form_schema_export.cpp
    src/core/theme_language/selector/theme_selector.cpp
    src/core/theme_language/custom_properties/theme_custom_properties.cpp
    src/core/theme_language/value/theme_value.cpp
    src/core/theme_language/material/theme_material_lowering.cpp
    src/core/theme_language/motion/theme_motion_lowering.cpp
    src/core/theme_language/media/theme_media_query.cpp
    src/core/theme_language/compiler/theme_compiler.cpp
    src/core/theme_language/package/theme_manifest.cpp
    src/core/theme_language/package/theme_header.cpp
    src/core/theme_language/package/theme_package.cpp
    src/core/json/json_reader/json_reader.cpp
    src/core/json/json_text/json_text.cpp
    src/core/docking/types/dock_types.cpp
    src/core/docking/dock_split_solver/dock_split_solver.cpp
    src/core/docking/dock_layout/dock_layout.cpp
    src/core/docking/dock_layout/dock_layout_edits.cpp
    src/core/docking/dock_layout/dock_layout_model.cpp
    src/core/docking/dock_layout/dock_layout_persistence.cpp
    src/core/docking/dock_layout/dock_layout_frames.cpp
    src/core/docking/dock_frames/dock_frames.cpp
    src/core/docking/dock_drop_targets/dock_drop_targets.cpp
    src/core/host/image/host_image.cpp
    src/core/host/image/host_image_pixels.cpp
    src/core/host/image/clipboard_image_wire.cpp
    src/core/host/image/clipboard_dib.cpp
    src/core/host/image/clipboard_png.cpp
    src/core/image/png_pixels.cpp
    src/core/image/resource_pixels.cpp
    src/core/image/picture_decode_queue.cpp
    src/core/image/picture_fit.cpp
    src/core/image/png_color.cpp
    src/core/image/png_scale.cpp
    src/core/image/color_conversion.cpp
    src/core/interpolation/interpolation.cpp
    # Not compiled in a high-integrity build (cmake/HighIntegrity.cmake).
    $<$<NOT:$<BOOL:${GUI_FORMS_HIGH_INTEGRITY}>>:src/core/host/frame_capture/frame_capture.cpp>
    src/core/host/compositor/window_backdrop.cpp
    src/core/host/types/host_types.cpp
    src/core/host/types/host_capabilities/host_capabilities.cpp
    src/core/host/types/host_locale/host_locale.cpp
    src/core/host/types/host_services_snapshot/host_services_snapshot.cpp
    src/core/host/types/host_session_snapshot/host_session_snapshot.cpp
    src/core/host/services/host_services.cpp
    src/core/host/printing/host_printing.cpp
    src/core/host/presentation/presentation_geometry.cpp
    src/core/host/presentation/presentation_trace.cpp
    src/core/host/presentation/presentation_shim.cpp
    src/core/host/presentation/host_scroll.cpp
    src/core/host/cursor_interaction/cursor_interaction.cpp
    src/core/types/cursor_image/cursor_image.cpp
    src/core/host/session/host_session.cpp
    src/core/host/windowing/desktop_coordinates.cpp
    src/core/host/windowing/host_windowing.cpp
    src/core/host/windowing/first_frame_show.cpp
    src/core/feedback/semantic_feedback/semantic_feedback.cpp
    src/core/display/chunk/display_chunk.cpp
    src/core/display/paint_list/paint_list.cpp
    src/core/display/paint_list/paint_list_writer.cpp
    src/core/display/paint_list/paint_list_recording.cpp
    src/core/display/paint_list/paint_list_compare.cpp
    src/core/display/paint_list/direct_emission.cpp
    src/core/display/paint_list/paint_keep_policy.cpp
    src/core/display/paint_list/paint_keeper.cpp
    src/core/display/extent/display_extent.cpp
    src/core/display/recording_painter/recording_painter.cpp
    src/core/display/group_effect/group_effect.cpp
    src/core/display/group_effect/group_mask.cpp
    src/core/display/frame_batch/frame_batch.cpp
    src/core/display/frame_plan/frame_plan.cpp
    src/core/display/frame_plan/generate_paint_item.cpp
    src/core/display/replay/replay_display_chunk.cpp
    src/core/display/snapshot/display_snapshot.cpp
    src/core/display/snapshot/splash_baker.cpp
    src/core/dispatcher/operation/dispatch_operation.cpp
    src/core/dispatcher/state/post_dispatch.cpp
    src/core/thread_records/thread_records_end.cpp
    src/core/dispatcher/window_dispatcher/dispatcher_handle.cpp
    src/core/scheduler/frame_request_token/frame_request_token.cpp
    src/core/scheduler/display_timing/display_timing.cpp
    src/core/scheduler/request/scheduled_frame_request.cpp
    src/core/surface_root/dispatcher/surface_root_dispatcher.cpp
    src/core/surface_root/surface_root.cpp
    src/core/surface_root/sub_surface/sub_surface.cpp
    src/core/surface_root/sub_surface/sub_surface_host.cpp
    src/core/surface_root/sub_surface/sub_surface_nodes.cpp
    src/core/surface_root/sub_surface/sub_surface_tool_tips.cpp
    src/core/surface_root/sub_surface/sub_surface_alerts.cpp
    src/core/surface_root/requests/surface_alerts.cpp
    src/core/surface_root/alerts/window_alerts.cpp
    src/core/tracker/parts/specified_parts.cpp
    src/core/tracker/presenter/presenter_records.cpp
    src/core/tracker/segment/segment.cpp
    src/core/surface_root/control_lookup/control_lookup.cpp
    src/core/window/lifecycle/window_lifecycle.cpp
    src/core/surface_root/lifecycle/surface_root_lifecycle.cpp
    src/core/window/document_area/window_document_area.cpp
    src/core/surface_root/typography/window_typography.cpp
    src/core/surface_root/update_scope/update_scope.cpp
    src/core/window/presentation/window_presentation.cpp
    src/core/window/frame/frame_sequence.cpp
    src/core/window/frame/sub_surface_frame.cpp
    src/core/window/frame/window_frame.cpp
    src/core/window/live_surface/sub_surface_host_pairing.cpp
    src/core/window/tool_tips/tool_tip_wrap_room.cpp
    src/core/surface_root/presentation/surface_root_presentation.cpp
    src/core/surface_root/presentation/surface_root_direct_items.cpp
    src/core/surface_root/specification/surface_root_specification.cpp
    src/core/surface_root/engines/surface_root_engines.cpp
    src/core/capture/specimen_states/specimen_states.cpp
    src/core/surface_root/scheduler/window_scheduler.cpp
    src/core/surface_root/engine_inputs/window_engine_inputs.cpp
    src/core/surface_root/engine_motion/window_engine_motion.cpp
    src/core/surface_root/overlay/overlay_token.cpp
    src/core/surface_root/tool_tips/tool_tip_bubble.cpp
    src/core/surface_root/tool_tips/tool_tip_presenter.cpp
    src/core/surface_root/tool_tips/tool_tip_width.cpp
    src/core/window/toasts/toast_presenter.cpp
    src/core/window/toasts/window_toasts.cpp
    src/core/surface_root/tool_tips/tool_tip_subjects.cpp
    src/core/surface_root/tool_tips/window_tool_tips.cpp
    src/core/surface_root/interaction/interaction_state.cpp
    src/core/surface_root/interaction/window_interaction.cpp
    src/core/surface_root/relative_pointer/window_relative_pointer.cpp
    src/core/surface_root/touch_pan/touch_hold_ring.cpp
    src/core/surface_root/touch_pan/window_touch_pan.cpp
    src/core/surface_root/accelerator/accelerator_token.cpp
    src/core/control/dispatcher/control_dispatcher.cpp
    src/core/component/call_out/call_out.cpp
    src/core/component/component/component.cpp
    src/core/component/component_container/component_container.cpp
    src/core/timer/timer/timer.cpp
    src/core/background_worker/background_worker.cpp
    src/core/control/content_region/content_region.cpp
    src/core/control/active_border/active_border.cpp
    src/core/control/active_border/control_active_border.cpp
    src/core/control/control/control.cpp
    src/core/control/stable_id/stable_id.cpp
    src/core/control/static_tree/control_factory/control_factory.cpp
    src/core/window/window.cpp
    src/core/surface_root/surface_root_tree.cpp
    src/core/surface_root/command_route/window_command_route.cpp
    src/core/commands/command_route/command_route.cpp
)
# Treat unchecked access to the root's poll scratch as a compile error.
if(EMSCRIPTEN)
    target_sources(gui_forms_core PRIVATE src/surface/web/page/page_fetch.cpp)
endif()
target_compile_options(gui_forms_core PRIVATE
    "$<$<COMPILE_LANG_AND_ID:CXX,Clang,AppleClang>:-Werror=thread-safety>")
target_link_libraries(gui_forms_core PUBLIC Threads::Threads GUIForms::Threading GUIForms::Memory stx_zlib::stx_zlib
    stx_png::stx_png)
if(TARGET gui_forms_stx_refresh)
    add_dependencies(gui_forms_core gui_forms_stx_refresh)
endif()
# The interpolation seam's private engine is stxlib::conv (in
# stxlib::algorithms, linked below; gui_forms_skia's draw_image resampler
# reaches it through gui_forms_text_engine); no stxlib::conv type is public.
# The 3D scene's surfaces are stxlib::conv too (gui_forms_plot_primitives).
# rtf_conversion's reader and writer; no stx_rtf2md type is public.
target_link_libraries(gui_forms_core PRIVATE stx_rtf2md::stx_rtf2md)
# The calling thread's stack as text, for diagnostics (the dispose trace).
if(WIN32)
    target_sources(gui_forms_core PRIVATE src/surface/windows/diagnostics/stack_text_windows.cpp)
else()
    target_sources(gui_forms_core PRIVATE src/surface/posix/diagnostics/stack_text_posix.cpp)
    # FreeBSD's backtrace and backtrace_symbols are in libexecinfo, not libc.
    # A program takes its archive, so a stripped base without
    # libexecinfo.so.1 (the Pi appliance) runs it; the archive is not
    # position independent, so a shared library (the C ABI's) takes the
    # shared one. It reads symbols with libelf, which the base keeps.
    if(CMAKE_SYSTEM_NAME STREQUAL "FreeBSD")
        target_link_libraries(gui_forms_core PRIVATE
            "$<IF:$<STREQUAL:$<TARGET_PROPERTY:TYPE>,EXECUTABLE>,-l:libexecinfo.a,execinfo>" elf)
    endif()
endif()
# stx_fontpack's loader, from the stx package (stx's stx_fontpack/README.md), which
# opens the embedded font pack (cmake/FontPack.cmake); no stx_fontpack type is public.
target_link_libraries(gui_forms_core PRIVATE stx_fontpack::stx_fontpack)
# The SVG reader (stx's stx_svg/README.md): stock icons, a theme's linked
# SVG resources and the public vector drawing read with it; no stx_svg type
# is public (VectorDrawing is opaque).
target_link_libraries(gui_forms_core PRIVATE stx_svg::stx_svg)

# stx_json, the one JSON reader (stx's stx_json/DESIGN.md), under
# detail::read_json (src/core/json/json_reader); no stx_json type is in
# GUI.Forms' public headers. Programs read their tools' arguments with it
# directly (include/gui_forms/automation/tools/model_tools.hpp).
target_link_libraries(gui_forms_core PRIVATE stx_json::stx_json)
if(GUI_FORMS_DEVELOPMENT_FONT_DIRECTORY)
    # The checkout's own faces: development_source_font_directory, offered after GUI_FORMS_FONT_DIR.
    target_compile_definitions(gui_forms_core PRIVATE
        GUI_FORMS_DEVELOPMENT_FONT_DIRECTORY="${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts")
endif()
# A program may link Core beside Application: Application links Core's
# archive whole into the program (gui_forms_application_library), so the
# ordinary mention draws no second copy. The generation-time refusal of the
# combination, which guarded against a static Core beside a shared
# Application, was retired with the shared library (one module, 2026-11-15).
# The static web build (cmake/WebStatic.cmake): what Core leaves out there
# (the message boxes' status icons baked at a window's start: the static
# host offers no message boxes).
if(GUI_FORMS_WEB_STATIC)
    target_compile_definitions(gui_forms_core PUBLIC GUI_FORMS_WEB_STATIC=1)
endif()
if(GUI_FORMS_CHECKED_BORROWS)
    target_compile_definitions(gui_forms_core PUBLIC GUI_FORMS_CHECKED_BORROWS=1)
    if(GUI_FORMS_EXPLICIT_BORROW_CONVERSIONS)
        target_compile_definitions(gui_forms_core PUBLIC GUI_FORMS_EXPLICIT_BORROW_CONVERSIONS=1)
    endif()
endif()
# The high-integrity configuration changes the declarations of the public
# headers (entries are compiled out), so a consumer compiles them the same way
# (cmake/HighIntegrity.cmake).
if(GUI_FORMS_HIGH_INTEGRITY)
    # The XML storage (src/core/xml/xml_document/xml_document.hpp) is
    # STXlib's bounded-only xml.hpp, whose STXLIB_XML_BOUNDED_ONLY is a
    # PUBLIC definition of stxlib::algorithms (STXlib's CMakeLists.txt, set
    # by cmake/HighIntegrity.cmake's package arguments). A package without
    # it is refused here, at configure, not at the first XML consumer.
    get_target_property(_gf_stxlib_algorithms_definitions stxlib::algorithms INTERFACE_COMPILE_DEFINITIONS)
    if(NOT _gf_stxlib_algorithms_definitions MATCHES "(^|;)STXLIB_XML_BOUNDED_ONLY(=1)?(;|$)")
        message(FATAL_ERROR "GUI_FORMS_HIGH_INTEGRITY=ON: the stx package's stxlib::algorithms was built "
                            "without STXLIB_XML_BOUNDED_ONLY (cmake/HighIntegrity.cmake passes it to "
                            "cmake/Stx.cmake's package build); rebuild the package, or give a "
                            "GUI_FORMS_STX_PREFIX built with it")
    endif()
    # Core links stxlib::algorithms privately, so its interface definitions
    # stop at Core; but the in-tree targets that include Core's XML headers
    # (the form compiler, the controls, the tests, the lab) compile
    # xml.hpp too. Core passes them on to its in-tree consumers, whatever
    # they link themselves; no installed header reads them.
    target_compile_definitions(gui_forms_core PUBLIC
        $<BUILD_INTERFACE:$<TARGET_PROPERTY:stxlib::algorithms,INTERFACE_COMPILE_DEFINITIONS>>)
    target_compile_definitions(gui_forms_core PUBLIC GUI_FORMS_HIGH_INTEGRITY=1)
    # The XML storage sizes' generated header (cmake/HighIntegrity.cmake),
    # which xml_document.hpp includes; the build tree's only.
    target_include_directories(gui_forms_core PUBLIC
                               $<BUILD_INTERFACE:${GUI_FORMS_HIGH_INTEGRITY_XML_CONFIGURATION_DIR}>)
    if(GUI_FORMS_HIGH_INTEGRITY_ALLOW_CLIPBOARD_TEXT)
        target_compile_definitions(gui_forms_core PUBLIC GUI_FORMS_HIGH_INTEGRITY_ALLOW_CLIPBOARD_TEXT=1)
    endif()
endif()
# The shadow frames, failure snapshots and the fail-fast boundary are
# STXlib's gates and frames (src/core/diagnostics/shadow_frames,
# src/core/failure); their state is stxlib_state's, shared by every module
# that links the core. PUBLIC: the hosts' native entries include
# src/core/failure/fail_fast.hpp, whose call_failing_fast is a gate.
target_link_libraries(gui_forms_core PUBLIC stxlib::boundary stxlib::state)
# The program's typefaces (src/core/resources/fonts/program_typefaces.cpp)
# are STXlib's glyph face (stxlib::glyphs, in stxlib::algorithms); no public
# header includes it. The text rasterizers that include the private header
# link stxlib::algorithms themselves. The markdown framework's CommonMark
# reader is stxlib::markdown, also in stxlib::algorithms; its header stays
# private to markdown.cpp.
target_link_libraries(gui_forms_core PRIVATE stxlib::algorithms)
if(GUI_FORMS_WEB_FALLBACK_FONTS_ON_DEMAND)
    target_compile_definitions(gui_forms_core PRIVATE GUI_FORMS_FALLBACK_FONTS_ON_DEMAND=1)
endif()
# Every bake, for a program that declares no fixed set (above).
# Installed too: a program built on the installed Core or module targets
# (not the Application package, whose dependency archive carries it) takes
# program_theme_bakes from it unless it defines its own.
target_link_libraries(gui_forms_core PUBLIC gui_forms_theme_bakes_all)
# The empty application identity, for a program that declares none (above).
target_link_libraries(gui_forms_core PUBLIC gui_forms_application_identity_none)
if(WIN32)
    target_compile_definitions(gui_forms_core PUBLIC _WIN32_WINNT=0x0A00 WINVER=0x0A00)
    if(MINGW)
        target_link_libraries(gui_forms_core PUBLIC winpthread)
    endif()
endif()
target_include_directories(gui_forms_core PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
target_include_directories(gui_forms_core PRIVATE
    ${CMAKE_CURRENT_BINARY_DIR}/generated/bundled_fonts
    ${CMAKE_CURRENT_BINARY_DIR}/generated/theme_packages
    ${CMAKE_CURRENT_BINARY_DIR}/generated/stock_icons)
target_compile_features(gui_forms_core PUBLIC cxx_std_20)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    # Inspection must account for every retained operation, including optional
    # development profiles. A missing case otherwise becomes a runtime throw.
    set_source_files_properties(src/core/surface_root/inspection/window_visual_inspection.cpp
        PROPERTIES COMPILE_OPTIONS "-Werror=switch")
endif()
set_target_properties(gui_forms_core PROPERTIES POSITION_INDEPENDENT_CODE ON)

# Sources several targets share, each compiled once (audit I1): an object
# library per source set, whose objects ($<TARGET_OBJECTS:...>) its users
# link. A shared source must read no build switch of its users, so the
# object compiled once is the object each would compile.
# The Windows build switches every Win32 source compiles with.
set(GUI_FORMS_WINDOWS_DEFINITIONS WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE _WIN32_WINNT=0x0A00 WINVER=0x0A00)
# The sealed font pages of the platform (bundled fonts, item 4): the hosts,
# the bundled font tests and the Skia diagnostics.
if(WIN32)
    add_library(gui_forms_sealed_pages_objects OBJECT src/surface/windows/fonts/sealed_pages_windows.cpp)
    target_compile_definitions(gui_forms_sealed_pages_objects PRIVATE ${GUI_FORMS_WINDOWS_DEFINITIONS})
elseif(EMSCRIPTEN)
    add_library(gui_forms_sealed_pages_objects OBJECT src/host/web/fonts/sealed_pages_web.cpp)
else()
    add_library(gui_forms_sealed_pages_objects OBJECT src/surface/posix/fonts/sealed_pages_posix.cpp)
endif()
target_link_libraries(gui_forms_sealed_pages_objects PRIVATE gui_forms_core)
set_target_properties(gui_forms_sealed_pages_objects PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(WIN32 AND GUI_FORMS_WINDOWS_TRANSACTIONAL_DIB)
    # The transactional DIB frame store: the Win32 host and three tests.
    add_library(gui_forms_dib_frame_store_objects OBJECT src/surface/windows/raster/dib_frame_store.cpp)
    target_include_directories(gui_forms_dib_frame_store_objects PRIVATE include src/surface/windows/raster)
    target_compile_definitions(gui_forms_dib_frame_store_objects PRIVATE ${GUI_FORMS_WINDOWS_DEFINITIONS})
    target_compile_features(gui_forms_dib_frame_store_objects PRIVATE cxx_std_20)
endif()

# The shared text engine: shaping, measurement and glyph coverage are
# STXlib's (stxlib::glyphs); bidi levels, UAX #14 line breaking and script
# runs are stxlib::textlayout's (until 2026-11-16 other libraries did this
# work). Both are in stxlib::algorithms.
add_library(gui_forms_text_engine STATIC
    src/render/text/shaping/text_shape_engine.cpp
    src/render/text/shaping/bounded_shape_workspace.cpp
    src/render/text/shaping/reusable_shape_workspace.cpp
    src/render/text/glyph_run/glyph_run_raster.cpp
)
target_include_directories(gui_forms_text_engine
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src/render/text/shaping
)
# The glyph-run rasterizer draws with STXlib's glyph face; PUBLIC because
# its header carries face_profile_version beside retained coverage.
target_link_libraries(gui_forms_text_engine PUBLIC gui_forms_core stxlib::algorithms)
target_compile_features(gui_forms_text_engine PUBLIC cxx_std_20)
if(GUI_FORMS_TEXT_LAYOUT_DIAGNOSTICS)
    target_compile_definitions(gui_forms_text_engine PUBLIC GUI_FORMS_TEXT_LAYOUT_DIAGNOSTICS=1)
endif()
if(GUI_FORMS_TEXT_LAYOUT_GEOMETRY_TRACE)
    target_compile_definitions(gui_forms_text_engine PUBLIC GUI_FORMS_TEXT_LAYOUT_GEOMETRY_TRACE=1)
endif()
set_target_properties(gui_forms_text_engine PROPERTIES
    POSITION_INDEPENDENT_CODE ON)


if(GUI_FORMS_BUILD_PREPARED_TEXT)
    target_sources(gui_forms_core PRIVATE
        src/core/text/prepared_window/prepared_window_input.cpp
        src/core/text/prepared_window/prepared_window_batch.cpp)
    find_package(Threads REQUIRED)
    # Core and Controls compile the same with or without this option: Painter
    # always declares draw_prepared_text, and the retained display list always
    # carries the prepared command, so toggling it adds sources but never
    # recompiles them. Only the renderer and the hosts see a definition.
    add_library(gui_forms_prepared_text_impl STATIC
        src/render/text/prepared_service.cpp
        src/render/text/prepared_window_shape.cpp
        src/render/text/prepared_window_session.cpp
        src/render/text/prepared_raster.cpp)
    target_link_libraries(gui_forms_prepared_text_impl
        PUBLIC gui_forms_core
        PRIVATE gui_forms_text_engine stxlib::algorithms Threads::Threads)
    target_compile_features(gui_forms_prepared_text_impl PUBLIC cxx_std_20)
    set_target_properties(gui_forms_prepared_text_impl PROPERTIES POSITION_INDEPENDENT_CODE ON)
endif()

if(GUI_FORMS_BUILD_TEXT_MASKS)
    find_package(Threads REQUIRED)
    add_library(gui_forms_text_masks_impl STATIC
        src/core/text/text_mask/text_mask_budget.cpp
        src/core/text/text_mask/text_mask_storage.cpp
        src/core/text/text_mask/text_mask_queue.cpp
        src/core/text/text_mask/text_mask_service.cpp
        src/render/text/text_mask/text_mask_fonts.cpp
        src/render/text/text_mask/text_mask_shape.cpp
        src/render/text/text_mask/text_mask_raster.cpp
        src/render/text/text_mask/text_mask_layout.cpp)
    target_link_libraries(gui_forms_text_masks_impl
        PUBLIC gui_forms_core
        PRIVATE Threads::Threads stxlib::algorithms)
    target_compile_features(gui_forms_text_masks_impl PUBLIC cxx_std_20)
    set_target_properties(gui_forms_text_masks_impl PROPERTIES POSITION_INDEPENDENT_CODE ON)
endif()

# Stage F's font substitution table. Configure validates it and lists the
# faces and licences it names (for the raster module's font directory); the
# build regenerates the C++ records whenever the JSON file changes.
include(cmake/FontSubstitution.cmake)
set(GUI_FORMS_FONT_SUBSTITUTION_TABLE ${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/font-substitution.json)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${GUI_FORMS_FONT_SUBSTITUTION_TABLE})
gui_forms_font_substitution_read(
    JSON ${GUI_FORMS_FONT_SUBSTITUTION_TABLE}
    FONT_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts
    FILES GUI_FORMS_SUBSTITUTION_FONT_FILES
    LICENCES GUI_FORMS_SUBSTITUTION_FONT_LICENCES)
set(GUI_FORMS_FONT_SUBSTITUTION_RECORDS
    ${CMAKE_CURRENT_BINARY_DIR}/generated/font_substitution/font_substitution_table.inc)
add_custom_command(
    OUTPUT ${GUI_FORMS_FONT_SUBSTITUTION_RECORDS}
    COMMAND ${CMAKE_COMMAND}
        -DTABLE=${GUI_FORMS_FONT_SUBSTITUTION_TABLE}
        -DFONT_DIRECTORY=${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts
        -DOUTPUT=${GUI_FORMS_FONT_SUBSTITUTION_RECORDS}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/generate_font_substitution.cmake
    DEPENDS
        ${GUI_FORMS_FONT_SUBSTITUTION_TABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/cmake/FontSubstitution.cmake
        ${CMAKE_CURRENT_SOURCE_DIR}/cmake/generate_font_substitution.cmake
    COMMENT "Generating the font substitution records"
    VERBATIM)

# GUI.Drawing is a renderer-free compatibility substrate.  It deliberately
# remains separate from the retained GUI.Forms core and from every host and
# raster adapter so consumers can use its value/resource semantics alone.
add_library(gui_drawing_core STATIC
    src/core/drawing/bitmap/bitmap.cpp
    src/core/drawing/brush/checker_brush.cpp
    src/core/drawing/brush/conic_gradient_brush.cpp
    src/core/drawing/brush/hatch_brush.cpp
    src/core/drawing/brush/linear_gradient_brush.cpp
    src/core/drawing/brush/path_gradient_brush.cpp
    src/core/drawing/brush/radial_gradient_brush.cpp
    src/core/drawing/brush/solid_brush.cpp
    src/core/drawing/color/color.cpp
    src/core/drawing/font/font.cpp
    src/core/drawing/font_substitution/font_substitution.cpp
    ${GUI_FORMS_FONT_SUBSTITUTION_RECORDS}
    src/core/drawing/geometry/point_i/point_i.cpp
    src/core/drawing/geometry/point_f/point_f.cpp
    src/core/drawing/geometry/rect_i/rect_i.cpp
    src/core/drawing/geometry/rect_f/rect_f.cpp
    src/core/drawing/graphics_path/graphics_path.cpp
    src/core/drawing/graphics_recorder/graphics_recorder.cpp
    src/core/drawing/image_attributes/image_attributes.cpp
    src/core/drawing/image_reference/image_reference.cpp
    src/core/drawing/image_snapshot/image_snapshot.cpp
    src/core/drawing/matrix/matrix.cpp
    src/core/drawing/object/drawing_object.cpp
    src/core/drawing/pen/pen.cpp
    src/core/drawing/region/region.cpp
    src/core/drawing/string_format/string_format.cpp
    src/core/drawing/texture_brush/texture_brush.cpp
    # The Painter's bridge for recorded GUI.Drawing (gd_*) commands, which
    # the Skia executor (gui_drawing_skia) also calls: here, since this
    # target links gui_forms_core (the Painter) beside the recorder.
    src/core/drawing/drawing_replay/drawing_replay.cpp
)
target_include_directories(gui_drawing_core PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
target_include_directories(gui_drawing_core PRIVATE
    ${CMAKE_CURRENT_BINARY_DIR}/generated/font_substitution)
target_compile_features(gui_drawing_core PUBLIC cxx_std_20)
# Drawing replay paints through the core's Painter (drawing_replay.cpp), so
# every program that links the drawing core links the core too.
# gui_forms_core builds no drawing source, so the link is one way. Drawing
# paths take STXlib's trigonometry (stxlib/math.hpp; drawing_support.hpp),
# in stxlib::algorithms.
target_link_libraries(gui_drawing_core PRIVATE gui_forms_core stxlib::algorithms)
# The public include directory it shares holds headers that include STXlib's
# (stxlib/optional.hpp), so its users get STXlib's include directory too; the
# link adds nothing, since gui_forms_core already links stxlib::boundary.
target_link_libraries(gui_drawing_core PUBLIC stxlib::boundary)
set_target_properties(gui_drawing_core PROPERTIES POSITION_INDEPENDENT_CODE ON)

# The GUI.Drawing C API (gui_forms/drawing_c_api.h). Its objects ship inside
# the C ABI library (cmake/CAbi.cmake), the one module for C and C#
# programs, which exports gd_get_api_v0 beside the gf_ entry points; the
# static archive made of them is for the in-tree tests, each its own module.
# A program that links the archive defines GD_C_API_STATIC, so the header
# declares the entry point without dllimport.
add_library(gui_drawing_c_api_objects OBJECT
    src/abi/drawing_c_api.cpp
)
if(WIN32)
    target_sources(gui_drawing_c_api_objects PRIVATE src/surface/windows/drawing/drawing_platform_windows.cpp)
else()
    target_sources(gui_drawing_c_api_objects PRIVATE src/abi/drawing_platform_stub.cpp)
endif()
# The thread's last error is an STXlib thread record (stxlib::state's
# registry; stxlib/thread_records.hpp).
target_link_libraries(gui_drawing_c_api_objects PRIVATE gui_drawing_core stxlib::boundary stxlib::state)
target_include_directories(gui_drawing_c_api_objects PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)
target_compile_definitions(gui_drawing_c_api_objects PRIVATE GD_C_API_BUILD)
set_target_properties(gui_drawing_c_api_objects PROPERTIES
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN YES
    POSITION_INDEPENDENT_CODE ON
)
add_library(gui_drawing_c_api STATIC $<TARGET_OBJECTS:gui_drawing_c_api_objects>)
target_link_libraries(gui_drawing_c_api PUBLIC gui_drawing_core stxlib::boundary stxlib::state)
if(WIN32)
    target_link_libraries(gui_drawing_c_api PUBLIC gdi32 user32)
endif()
target_include_directories(gui_drawing_c_api PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)
target_compile_definitions(gui_drawing_c_api INTERFACE GD_C_API_STATIC)
set_target_properties(gui_drawing_c_api PROPERTIES LINKER_LANGUAGE CXX)
# The drawing ABI and its raster are installed inside the C ABI library
# (cmake/CAbi.cmake: GUIForms::CAbi exports gd_get_api_v0, whose table's
# raster_initialize installs the raster), not as libraries of their own: a C
# or C# program loads one module.
#
# The table's raster_initialize calls gui_drawing_raster_module_initialize
# (src/abi/drawing_raster_service.h), which the raster objects define. A
# program of the archive above without them links this one instead, whose
# raster_initialize fails GD_ERROR_NOT_AVAILABLE; never both.
add_library(gui_drawing_raster_absent STATIC src/abi/drawing_raster_absent.cpp)
target_include_directories(gui_drawing_raster_absent PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include)
set_target_properties(gui_drawing_raster_absent PROPERTIES
    CXX_VISIBILITY_PRESET hidden
    POSITION_INDEPENDENT_CODE ON)

add_library(gui_forms_host_headless STATIC
    src/host/headless/capabilities/headless_capabilities.cpp
    src/host/headless/services/headless_host_services.cpp
    src/host/headless/session/headless_host.cpp
    src/host/headless/application/headless_application.cpp
)
target_include_directories(gui_forms_host_headless PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src/host/headless
)
target_link_libraries(gui_forms_host_headless PUBLIC gui_forms_core)

# The plots package's public primitives (IMGUI_IMPLOT_STUDY B.3): series
# columns, scales, ticks, axes, decimation, colormaps, picking, the view
# model, legend layout, signal programs and the batched mark painters.
# Beside the core and the controls; the controls link it for Sparkline.
add_library(gui_forms_plot_primitives STATIC
    # The graphics engine (include/gui_forms/graphics): the retained 2D scene
    # and its coverage rasterizer, stroker and paint kernels, the 3D scene
    # over stx_raster3d (the 3D plots' renderer), and the LiveSurface
    # presenter. The plots draw through the same kernels.
    src/graphics/graphics_types.cpp
    src/graphics/coverage/coverage_raster.cpp
    src/graphics/stroke/stroke_outline.cpp
    src/graphics/paint/paint_kernels.cpp
    src/graphics/graphics_scene/graphics_scene.cpp
    src/graphics/graphics_scene3d/graphics_scene3d.cpp
    src/graphics/graphics_presenter/graphics_presenter.cpp
    src/plots/axis/axis.cpp
    src/plots/chart_marks/chart_marks.cpp
    src/plots/colormap/colormap.cpp
    src/plots/mark_painters/mark_painters.cpp
    src/plots/plot3d_scene/plot3d_scene.cpp
    src/plots/plot_legend/plot_legend.cpp
    src/plots/plot_transform/plot_transform.cpp
    src/plots/plot_view_model/plot_view_model.cpp
    src/plots/scale/scale.cpp
    src/plots/series_picker/series_picker.cpp
    src/plots/series_ring_channel/series_ring_channel.cpp
    src/plots/series_view/series_view.cpp
    src/plots/signal_program/signal_program.cpp
    src/plots/tick_generator/tick_generator.cpp
)
target_include_directories(gui_forms_plot_primitives PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
target_link_libraries(gui_forms_plot_primitives PUBLIC gui_forms_core)
# The scales' log10 and powers and the colormaps' sRGB curve are STXlib's
# (stxlib/math.hpp).
target_link_libraries(gui_forms_plot_primitives PRIVATE stxlib::algorithms)
# The 3D scene's private renderer (D5), which draws stxlib::conv::Surface (its
# CONV surfaces, linked above through stxlib::algorithms); no stx type is public.
target_link_libraries(gui_forms_plot_primitives PRIVATE stx_raster3d::stx_raster3d)
set_target_properties(gui_forms_plot_primitives PROPERTIES POSITION_INDEPENDENT_CODE ON)
# The signal programs, verified by the plugin's effect pass like the effect
# programs (make_signal_entry; cmake/LocalizablePlugin.cmake).
gui_forms_verify_effects(gui_forms_plot_primitives
    SOURCES src/plots/signal_program/signal_program.cpp)

add_library(gui_forms_controls STATIC
    src/controls/basic/basic_control_rendering.cpp
    src/controls/form_document_export/form_document_export.cpp
    src/controls/form_documents/form_documents.cpp
    src/controls/form_documents/form_mockup.cpp
    src/controls/form_catalog/form_catalog.cpp
    src/controls/connected_controls/connected_controls.cpp
    src/controls/panel/panel.cpp
    src/controls/layout_audit/layout_audit.cpp
    src/controls/panel/group_box/group_box.cpp
    src/controls/panel/picture_box/picture_box.cpp
    src/controls/label/label.cpp
    src/controls/shared_property_enums/shared_property_enums.cpp
    src/controls/text_block/text_block.cpp
    src/controls/badge/badge.cpp
    src/controls/indicator_lamp/indicator_lamp.cpp
    src/controls/content_surface/content_surface.cpp
    src/controls/content_text_editor/content_text_editor.cpp
    src/controls/info_banner/info_banner.cpp
    src/controls/empty_state/empty_state.cpp
    src/controls/spinner/spinner.cpp
    src/controls/progress_ring/progress_ring.cpp
    src/controls/progress_ring/ring_dots.cpp
    src/controls/toast/toast.cpp
    src/controls/settings/settings.cpp
    src/controls/settings/settings_schema.cpp
    src/controls/button_base/button_base.cpp
    src/controls/button_base/button/button.cpp
    src/controls/button_base/button/drop_down_button/drop_down_button.cpp
    src/controls/button_base/check_box/check_box.cpp
    src/controls/button_base/toggle_switch/toggle_switch.cpp
    src/controls/button_base/radio_button/radio_button.cpp
    src/controls/button_base/link_label/link_label.cpp
    src/controls/raster_canvas/raster_canvas.cpp
    src/controls/panel/breadcrumb_trail/breadcrumb_trail.cpp
    src/controls/panel/cut_off_text/cut_off_text_reveal.cpp
    src/controls/panel/tree_view/tree_view.cpp
    src/controls/panel/object_view/object_view.cpp
    src/controls/panel/list_view/list_view.cpp
    src/controls/panel/tree_list_view/tree_list_view.cpp
    src/controls/hit_areas/hit_areas.cpp
    src/controls/panel/card/card.cpp
    src/controls/container/master_detail_view/master_detail_view.cpp
    src/controls/collections/expandable_sections.cpp
    src/controls/collections/row_height_index.cpp
    src/controls/collections/column_strip.cpp
    src/controls/virtual_rows_view/virtual_rows_view.cpp
    src/controls/virtual_rows_view/virtual_rows_columns.cpp
    src/controls/window_capsule/window_capsule.cpp
    src/controls/window_capsule/window_capsule_gesture.cpp
    src/controls/collections/choice_group.cpp
    src/controls/collections/command_bar.cpp
    src/controls/commands/command/command.cpp
    src/controls/commands/command_directory/command_directory.cpp
    src/controls/automation/marks/automation_marks.cpp
    src/controls/automation/tools/automation_tools.cpp
    src/controls/commands/command_binding/command_binding.cpp
    src/controls/rules/rule/rule.cpp
    src/controls/rules/rule_set/rule_set.cpp
    src/controls/rules/window_rules/window_rules.cpp
    src/controls/menu/context_menu/context_menu.cpp
    src/controls/menu/menu_strip/menu_strip.cpp
    src/controls/tool_strip/tool_strip.cpp
    src/controls/tool_strip/strip_merge.cpp
    src/controls/pages/navigation_pane/navigation_pane.cpp
    src/controls/quick_access_toolbar/quick_access_toolbar.cpp
    src/controls/quick_access_toolbar/ribbon_state.cpp
    src/controls/tool_strip_panel/tool_strip_panel.cpp
    src/controls/tool_strip_container/tool_strip_container.cpp
    src/controls/binding_navigator/binding_navigator.cpp
    src/controls/ribbon/ribbon.cpp
    src/controls/ribbon/ribbon_merge.cpp
    src/controls/ribbon/ribbon_contextual.cpp
    src/controls/ribbon/ribbon_application_menu.cpp
    src/controls/ribbon/ribbon_file_area.cpp
    src/controls/backstage_view/backstage_view.cpp
    src/controls/ribbon/ribbon_group_overlay.cpp
    src/controls/ribbon/ribbon_scaling.cpp
    src/controls/status_strip/status_strip.cpp
    src/controls/pages/page_strip/page_strip.cpp
    src/controls/pages/page_view/page_view.cpp
    src/controls/docking/dock_navigator/dock_navigator.cpp
    src/controls/docking/dock_workspace/dock_workspace.cpp
    src/controls/docking/dock_workspace/dock_workspace_mdi.cpp
    src/controls/docking/dock_site/dock_site.cpp
    src/controls/docking/dock_site/dock_site_drag.cpp
    src/controls/docking/dock_site/dock_site_frames.cpp
    src/controls/drag_gesture/drag_gesture.cpp
    src/controls/docking/dock_site/dock_site_auto_hide.cpp
    src/controls/data_grid_view/data_grid_view.cpp
    src/controls/data_grid_view/data_grid_view_parts.cpp
    src/controls/data_grid_view/data_grid_view_rows.cpp
    src/controls/data_grid_view/data_grid_view_bound_index.cpp
    src/controls/data_grid_view/data_grid_view_row_heights.cpp
    src/controls/data_grid_view/data_grid_view_row_order.cpp
    src/controls/data_grid_view/data_grid_view_cells.cpp
    src/controls/data_grid_view/data_grid_view_cells_region.cpp
    src/controls/task_dialog/task_dialog.cpp
    src/controls/task_dialog/input_box.cpp
    src/controls/frame_chrome/frame_chrome.cpp
    src/controls/notify_icon/notify_icon.cpp
    src/controls/toast_notification/toast_notification.cpp
    src/controls/file_dialog/file_dialog_support.cpp
    src/controls/file_dialog/file_dialog_types.cpp
    src/controls/open_file_dialog/open_file_dialog.cpp
    src/controls/save_file_dialog/save_file_dialog.cpp
    src/controls/color_dialog/color_dialog.cpp
    src/controls/folder_browser_dialog/folder_browser_dialog.cpp
    src/controls/message_box/message_box.cpp
    src/controls/thread_exception_dialog/thread_exception_dialog.cpp
    src/controls/about_dialog/about_dialog.cpp
    src/controls/print_dialog/print_dialog.cpp
    src/controls/print_dialog/print_settings_panel.cpp
    src/controls/business_card/business_card.cpp
    src/controls/business_card/card_turn.cpp
    src/controls/callout/callout.cpp
    src/controls/instruments/dial/dial.cpp
    src/controls/instruments/gauge_base/gauge_base.cpp
    src/controls/instruments/gauge_base/linear_gauge/linear_gauge.cpp
    src/controls/instruments/gauge_base/radial_gauge/radial_gauge.cpp
    src/controls/instruments/seven_segment_display/seven_segment_display.cpp
    src/controls/instruments/lcd/lcd_backlight.cpp
    src/controls/instruments/lcd/lcd_controls_shared.cpp
    src/controls/instruments/lcd/lcd_pane.cpp
    src/controls/instruments/lcd/lcd_gauge.cpp
    src/controls/lookup_combo_box/lookup_combo_box.cpp
    src/controls/dialog_presentation/dialog_presentation.cpp
    src/controls/modal_layer/modal_layer.cpp
    src/controls/step_indicator/step_indicator.cpp
    src/controls/wizard/wizard.cpp
    src/controls/wizard/wizard_page/wizard_page.cpp
    src/controls/ribbon_gallery/ribbon_gallery.cpp
    src/controls/ribbon_gallery/ribbon_gallery_parts.cpp
    src/controls/ribbon_font_control/ribbon_font_control.cpp
    src/controls/ribbon_color_picker/ribbon_color_picker.cpp
    src/controls/commands/gallery_command/gallery_command.cpp
    src/controls/commands/font_command/font_command.cpp
    src/controls/commands/color_command/color_command.cpp
    src/controls/panel/anchored_overlay_layer/anchored_overlay_placement/anchored_overlay_placement.cpp
    src/controls/panel/anchored_overlay_layer/anchored_overlay_layer.cpp
    src/controls/scrollable_control/container_control/container_control.cpp
    src/controls/scrollable_control/container_control/layout_operators.cpp
    src/controls/scrollable_control/container_control/user_control/user_control.cpp
    src/controls/composite_control/composite_evaluator.cpp
    src/controls/composite_control/composite_control.cpp
    src/controls/composite_control/composite_children.cpp
    src/controls/composite_control/composite_forms.cpp
    src/controls/panel/scaled_panel/scaled_panel.cpp
    src/controls/panel/form_layout/form_layout.cpp
    src/controls/panel/group_box/scaled_group_box/scaled_group_box.cpp
    src/controls/scrollable_control/container_control/flow_layout_panel_compat/flow_layout_panel_compat.cpp
    src/controls/scrollable_control/container_control/flex_panel/flex_panel.cpp
    src/controls/scrollable_control/container_control/grid_panel/grid_panel.cpp
    src/controls/scrollable_control/container_control/block_panel/block_panel.cpp
    src/controls/scrollable_control/container_control/layout_style_property.cpp
    src/controls/scrollable_control/container_control/out_of_flow.cpp
    src/controls/scrollable_control/container_control/table_layout_panel_compat/table_layout_panel_compat.cpp
    src/controls/scrollable_control/container_control/responsive_track_panel/responsive_track_panel.cpp
    src/controls/scrollable_control/container_control/command_overflow_panel/command_overflow_panel.cpp
    src/controls/scrollable_control/container_control/tab_control/tab_page/tab_page.cpp
    src/controls/scrollable_control/container_control/tab_control/tab_control.cpp
    src/controls/scrollable_control/container_control/split_container/splitter_panel/splitter_panel.cpp
    src/controls/scrollable_control/container_control/split_container/splitter_grip.cpp
    src/controls/scrollable_control/container_control/split_container/split_container.cpp
    src/controls/splitter/splitter.cpp
    src/controls/node_canvas/node_graph/node_graph.cpp
    src/controls/node_canvas/node_graph/node_graph_document.cpp
    src/controls/node_canvas/link_router/link_router.cpp
    src/controls/node_canvas/node_canvas.cpp
    src/controls/node_canvas/node_canvas_input.cpp
    src/controls/node_canvas/node_canvas_paint.cpp
    src/controls/panel/date_time_picker/date_time_utilities.cpp
    src/controls/panel/date_time_picker/calendar_grid/calendar_grid.cpp
    src/controls/panel/date_time_picker/date_time_value/date_time_value.cpp
    src/controls/panel/date_time_picker/date_time_format_provider/date_time_format_provider.cpp
    src/controls/panel/date_time_picker/calendar_overlay_layer/calendar_overlay_layer.cpp
    src/controls/panel/date_time_picker/calendar_overlay/calendar_overlay.cpp
    src/controls/panel/date_time_picker/date_time_picker.cpp
    src/controls/panel/month_calendar/month_calendar.cpp
    src/controls/drawing_surface/drawing_surface.cpp
    src/controls/svg_item/svg_item.cpp
    src/controls/metrics_view/metrics_view.cpp
    src/controls/specimen/stock_specimens/stock_specimens.cpp
    src/controls/panel/text_box_base/text_box_base.cpp
    src/controls/panel/text_box/text_box.cpp
    src/controls/panel/text_editing/text_editing_engine.cpp
    src/controls/panel/rich_text_box/rich_text_box.cpp
    src/controls/panel/rich_text_box/rich_text_box_bar.cpp
    src/controls/panel/rich_text_box/rich_text_box_format.cpp
    src/controls/panel/rich_text_box/rich_text_box_layout.cpp
    src/controls/panel/text_box/text_box_scroll.cpp
    src/controls/panel/text_box/text_box_auto_complete.cpp
    src/controls/panel/text_box/text_box_decorations.cpp
    src/controls/panel/text_box/text_decorations/text_decorations.cpp
    src/controls/panel/text_box/auto_complete/auto_complete.cpp
    src/controls/panel/list_control/list_control.cpp
    src/controls/panel/list_box/list_box.cpp
    src/controls/panel/list_box/checked_list_box/checked_list_box.cpp
    src/controls/panel/combo_box/drop_down_layer.cpp
    src/controls/panel/combo_box/combo_box.cpp
    src/controls/panel/up_down/spin_buttons.cpp
    src/controls/panel/up_down/up_down_base.cpp
    src/controls/panel/domain_up_down/domain_up_down.cpp
    src/controls/panel/token_box/token_box.cpp
    src/controls/search_field/search_field.cpp
    src/controls/button_text_box/button_text_box.cpp
    src/controls/popup_container_box/popup_container_box.cpp
    src/controls/checked_combo_box/checked_combo_box.cpp
    src/controls/panel/masked_text_box/masked_text_provider/masked_text_provider.cpp
    src/controls/panel/masked_text_box/masked_text_box.cpp
    src/controls/panel/numeric_up_down/numeric_up_down.cpp
    src/controls/panel/flags_value_editor/property_editor_drop_down_layer/property_editor_drop_down_layer.cpp
    src/controls/panel/flags_value_editor/flags_value_editor.cpp
    src/controls/panel/font_dialog/font_dialog.cpp
    src/controls/panel/color_value_editor/color_value_editor.cpp
    src/controls/color_picker/color_picker.cpp
    src/controls/inspection/property_row_spec/property_row_spec.cpp
    src/controls/inspection/property_value_converter_registry/property_value_converter_registry.cpp
    src/controls/inspection/property_editor_registry/property_editor_registry.cpp
    src/controls/panel/property_list/property_list.cpp
    src/controls/panel/property_grid/property_grid.cpp
    src/core/resources/image_list/image_list/image_list.cpp
    src/controls/guidance/error_layer/error_layer.cpp
    src/controls/guidance/error_glyph/error_glyph.cpp
    src/controls/guidance/error_provider/error_provider.cpp
    src/controls/guidance/help_provider/help_provider.cpp
    src/controls/laid_text_selection/laid_text_selection.cpp
    src/controls/help/help_book/help_book.cpp
    src/controls/help/help_book_viewer/help_book_viewer.cpp
    src/controls/help/help_book_system/help_book_system.cpp
    src/controls/help/help_print/help_print.cpp
    src/controls/panel/material_panel/material_panel.cpp
    src/controls/range_control/range_control_rendering.cpp
    src/controls/range_control/progress_bar/progress_bar_effects.cpp
    src/controls/range_control/range_control.cpp
    src/controls/range_control/value_bar/value_text.cpp
    src/controls/range_control/value_bar/value_bar.cpp
    src/controls/range_control/track_bar/track_bar.cpp
    src/controls/range_control/rating/rating.cpp
    src/controls/range_control/timeline_strip/timeline_strip.cpp
    src/controls/range_control/progress_bar/progress_bar.cpp
    src/controls/instruments/sweep_scope/sweep_scope.cpp
    src/controls/instruments/sweep_scope/sweep_scope_effects.cpp
    src/controls/link_flow/link_flow_effects.cpp
    src/controls/interaction_cues/interaction_cue_effects.cpp
    src/controls/instruments/sparkline/sparkline.cpp
    src/controls/plots/plot_axis_item/plot_axis_item.cpp
    src/controls/plots/plot_series_item/plot_series_item.cpp
    src/controls/plots/plot_series_item/plot_series_item_custom.cpp
    src/controls/plots/plot_series_item/plot_series_chart_marks.cpp
    src/controls/plots/plot_annotation_item/plot_annotation_item.cpp
    src/controls/plots/plot_view/plot_engine.cpp
    src/controls/plots/pie_chart/pie_chart.cpp
    src/controls/plots/plot_view/plot_view.cpp
    src/controls/plots/plot_view/plot_view_live.cpp
    src/controls/plots/plot_view/plot_view_links.cpp
    src/controls/plots/plot3d_view/plot3d_view.cpp
    src/controls/built_in_effect_registry/built_in_effect_registry.cpp
    src/controls/range_control/scroll_bar/scroll_bar.cpp
    src/controls/range_control/scroll_bar/h_scroll_bar/h_scroll_bar.cpp
    src/controls/range_control/scroll_bar/v_scroll_bar/v_scroll_bar.cpp
    src/controls/scrollable_control/scroll_properties/scroll_properties.cpp
    src/controls/scrollable_control/scrollable_control.cpp
    src/controls/ribbon_tool_tip/ribbon_tool_tip_layer/ribbon_tool_tip_layer.cpp
    src/controls/tool_tip/tool_tip.cpp
    src/controls/ribbon_tool_tip/ribbon_tool_tip_bubble.cpp
    src/controls/ribbon_tool_tip/ribbon_tool_tip.cpp
)
target_include_directories(gui_forms_controls PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
# STXlib reaches only the controls' private row height index
# (src/controls/collections/row_height_index.hpp); no public header includes
# it, and VirtualRowsView, TreeListView and DataGridView use that adapter only.
target_link_libraries(gui_forms_controls PRIVATE stxlib::algorithms)
# The plots package's controls (PlotView, its items, Sparkline) draw through
# the public plot primitives.
target_link_libraries(gui_forms_controls PUBLIC gui_forms_core gui_drawing_core gui_forms_plot_primitives)
set_target_properties(gui_forms_controls gui_forms_host_headless PROPERTIES
    POSITION_INDEPENDENT_CODE ON)
# The files that register effect programs, verified by the plugin's effect
# pass (cmake/LocalizablePlugin.cmake, gui_forms_verify_effects).
gui_forms_verify_effects(gui_forms_controls
    SOURCES src/controls/range_control/progress_bar/progress_bar_effects.cpp
            src/controls/instruments/sweep_scope/sweep_scope_effects.cpp
            src/controls/link_flow/link_flow_effects.cpp
            src/controls/interaction_cues/interaction_cue_effects.cpp)

# The lab library (audit F9): controls a product uses that are not part of
# the installed library. CorrespondenceView, ReviewCard and InstrumentRack
# (with its private RackModulePanel and the sort kernels, F10) serve the File
# Manager demoboard; their headers are lab/include/gui_forms_lab/<name>.hpp.
# Always built with the tree; installed only with GUI_FORMS_INSTALL_LAB, as
# GUIForms::Lab in its own export set and component. Its sources reach the
# controls library's private helpers (src/controls), so it links that
# library; installed, it names no GUI.Forms library (the SDK's linking rule,
# as for the Gallery model): the program links GUIForms::Application or
# GUIForms::Controls, so a process holds one engine.
# The installed Gallery model needs it, so it follows GUI_FORMS_INSTALL_GALLERY_MODEL.
option(GUI_FORMS_INSTALL_LAB "Install the optional gui_forms_lab library (GUIForms::Lab)"
       ${GUI_FORMS_INSTALL_GALLERY_MODEL})
add_library(gui_forms_lab STATIC
    lab/src/correspondence_view.cpp
    lab/src/review_card.cpp
    lab/src/rack_module_panel.cpp
    lab/src/instrument_rack.cpp
)
target_include_directories(gui_forms_lab PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/lab/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
target_include_directories(gui_forms_lab PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/controls)
target_link_libraries(gui_forms_lab PUBLIC $<BUILD_INTERFACE:gui_forms_controls> $<INSTALL_INTERFACE:GUIForms::Controls>)
set_target_properties(gui_forms_lab PROPERTIES POSITION_INDEPENDENT_CODE ON EXPORT_NAME Lab)
add_library(GUIForms::Lab ALIAS gui_forms_lab)
if(GUI_FORMS_INSTALL_LAB)
    install(TARGETS gui_forms_lab EXPORT GUIFormsLabTargets
            ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR} COMPONENT lab)
    install(DIRECTORY lab/include/gui_forms_lab DESTINATION ${CMAKE_INSTALL_INCLUDEDIR} COMPONENT lab)
    install(EXPORT GUIFormsLabTargets
            FILE GUIFormsLabTargets.cmake
            NAMESPACE GUIForms::
            DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/GUIForms
            COMPONENT lab)
endif()

# The demonstration controls (audit F9): EasingPreview, TypographySpecimen,
# VisualInspectorView and VisualInspectorOverlay, which no product uses. They
# serve the Gallery, the lab programs and their tests; headers are
# demo/lab_controls/include/gui_forms_demo/<name>.hpp. Installed only with
# the Gallery model (GUI_FORMS_INSTALL_GALLERY_MODEL), in the demo_controls
# component, never with the core library; installed, it names no GUI.Forms
# library, like the model.
add_library(gui_forms_demo_controls STATIC
    demo/lab_controls/src/easing_preview.cpp
    demo/lab_controls/src/typography_specimen.cpp
    demo/lab_controls/src/visual_inspector_view.cpp
)
target_include_directories(gui_forms_demo_controls PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/demo/lab_controls/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
target_include_directories(gui_forms_demo_controls PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/controls)
target_link_libraries(gui_forms_demo_controls PUBLIC $<BUILD_INTERFACE:gui_forms_controls> $<INSTALL_INTERFACE:GUIForms::Controls>)
set_target_properties(gui_forms_demo_controls PROPERTIES POSITION_INDEPENDENT_CODE ON EXPORT_NAME DemoControls)

if(GUI_FORMS_BUILD_FORM_COMPILER)
    # The form compiler (stage FD5): a form document's C++ header, generated
    # with the loader's parser, model and registry schema.
    add_executable(gui_forms_form_compiler
        tools/form_compiler/form_compiler.cpp
        tools/form_compiler/form_catalog.cpp
        tools/form_compiler/form_core_catalog.cpp
    )
    target_link_libraries(gui_forms_form_compiler PRIVATE gui_forms_controls)
    set_target_properties(gui_forms_form_compiler PROPERTIES EXPORT_NAME form_compiler)
    add_executable(GUIForms::form_compiler ALIAS gui_forms_form_compiler)
    # Its own export set, so a build without it installs no reference to it.
    install(TARGETS gui_forms_form_compiler EXPORT GUIFormsFormCompilerTargets
            RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    install(EXPORT GUIFormsFormCompilerTargets
            FILE GUIFormsFormCompilerTargets.cmake
            NAMESPACE GUIForms::
            DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/GUIForms)
    # The Gallery's form compiler (audit F9): the installed compiler's
    # program with the lab and demonstration controls as extension types
    # (form_lab_catalog.cpp), for the pages that name them. Never installed,
    # and not built in a high-integrity build, which has no Gallery.
    if(NOT GUI_FORMS_HIGH_INTEGRITY)
    add_executable(gui_forms_form_compiler_lab
        tools/form_compiler/form_compiler.cpp
        tools/form_compiler/form_catalog.cpp
        tools/form_compiler/form_lab_catalog.cpp
    )
    target_link_libraries(gui_forms_form_compiler_lab PRIVATE gui_forms_lab gui_forms_demo_controls)
    endif()
    # The theme check (owner request 2026-11-09): a program's theme packages
    # compiled at build time (gui_forms_add_theme_check), so a bad sheet
    # fails the build, not Application::create. Built and installed with
    # the form compiler, the SDK's other build-time tool.
    add_executable(gui_forms_theme_check tools/theme_check/theme_check.cpp)
    target_link_libraries(gui_forms_theme_check PRIVATE gui_forms_controls)
    set_target_properties(gui_forms_theme_check PROPERTIES EXPORT_NAME theme_check)
    add_executable(GUIForms::theme_check ALIAS gui_forms_theme_check)
    install(TARGETS gui_forms_theme_check EXPORT GUIFormsThemeCheckTargets
            RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    install(EXPORT GUIFormsThemeCheckTargets
            FILE GUIFormsThemeCheckTargets.cmake
            NAMESPACE GUIForms::
            DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/GUIForms)
    # The helpbook compiler (help plan stage 4): a program's help compiled
    # and checked at build time (gui_forms_embed_helpbook,
    # cmake/GUIFormsHelpbook.cmake), so a broken link fails the build.
    # Built and installed with the form compiler, the SDK's other
    # build-time tools.
    add_executable(gui_forms_helpbook_compiler tools/helpbook_compiler/helpbook_compiler.cpp)
    target_link_libraries(gui_forms_helpbook_compiler PRIVATE gui_forms_controls)
    set_target_properties(gui_forms_helpbook_compiler PROPERTIES EXPORT_NAME helpbook_compiler)
    add_executable(GUIForms::helpbook_compiler ALIAS gui_forms_helpbook_compiler)
    install(TARGETS gui_forms_helpbook_compiler EXPORT GUIFormsHelpbookCompilerTargets
            RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    install(EXPORT GUIFormsHelpbookCompilerTargets
            FILE GUIFormsHelpbookCompilerTargets.cmake
            NAMESPACE GUIForms::
            DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/GUIForms)
    # GUI.Forms application identity's icon tool
    # (cmake/GUIFormsApplicationIdentity.cmake): the .ico, .icns, hicolor
    # sizes and compiled-in identity from one SVG or PNG source, drawn with
    # Core's vector drawing and PNG path. Built and installed with the form
    # compiler, the SDK's other build-time tools; a cross build runs the
    # host's (cmake/HostTools.cmake).
    add_executable(gui_forms_icon_tool tools/icon_tool/icon_tool.cpp)
    target_compile_features(gui_forms_icon_tool PRIVATE cxx_std_20)
    target_link_libraries(gui_forms_icon_tool PRIVATE gui_forms_core stx_png::stx_png stxlib::boundary stxlib::state)
    set_target_properties(gui_forms_icon_tool PROPERTIES EXPORT_NAME icon_tool)
    add_executable(GUIForms::icon_tool ALIAS gui_forms_icon_tool)
    install(TARGETS gui_forms_icon_tool EXPORT GUIFormsIconToolTargets
            RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    install(EXPORT GUIFormsIconToolTargets
            FILE GUIFormsIconToolTargets.cmake
            NAMESPACE GUIForms::
            DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/GUIForms)
endif()
# gui_forms_add_form(): form documents generated at build time, here and for
# SDK consumers.
include(cmake/GUIFormsForms.cmake)
install(FILES cmake/GUIFormsForms.cmake DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/GUIForms)
# The host-tool mechanism, for consumers (GUIFormsConfig.cmake includes it):
# a cross-compiled SDK's form compiler and theme check are target programs.
install(FILES cmake/HostTools.cmake DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/GUIForms RENAME GUIFormsHostTools.cmake)
include(cmake/GUIFormsThemes.cmake)
include(cmake/GUIFormsHelpbook.cmake)
install(FILES cmake/GUIFormsHelpbook.cmake DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/GUIForms)
install(FILES cmake/GUIFormsThemes.cmake cmake/GUIFormsThemeEmbed.cmake
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/GUIForms)
# gui_forms_application_identity(): a program's icon, name, version, vendor
# and identifier in its executable and package, here and for SDK consumers.
include(cmake/GUIFormsApplicationIdentity.cmake)
install(FILES cmake/GUIFormsApplicationIdentity.cmake cmake/GUIFormsApplicationInfo.plist.in
              tools/check_application_identity.py
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/GUIForms)
# The ledgers an importer maps Windows Forms names through (controls,
# members and the recorded behaviour differences), for tools built against
# the SDK: the WinForms converter in gui_forms_tools generates its member
# table from them.
install(FILES manifests/controls.json manifests/members.json manifests/winforms-divergences.json
        DESTINATION ${CMAKE_INSTALL_DATADIR}/GUIForms/ledgers)
# The API reference sources (the library pages and the generated per-type
# pages), so a tool built against the SDK (the devkit's Pocket Reference)
# can make its pack from the installed toolkit, with REVISION naming the
# commit they come from: GUI_FORMS_SOURCE_REVISION when given, else the
# source checkout's HEAD at install time, else no REVISION file.
file(GLOB gui_forms_api_library_pages CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/docs/api/library.*.rst")
file(GLOB gui_forms_api_generated_pages CONFIGURE_DEPENDS
     "${CMAKE_CURRENT_SOURCE_DIR}/docs/api/generated/gui_forms.*.rst")
install(FILES ${gui_forms_api_library_pages} DESTINATION ${CMAKE_INSTALL_DATADIR}/GUIForms/docs/api)
install(FILES ${gui_forms_api_generated_pages} DESTINATION ${CMAKE_INSTALL_DATADIR}/GUIForms/docs/api/generated)
set(GUI_FORMS_SOURCE_REVISION "" CACHE STRING
    "The 40-hex commit the installed API reference comes from (empty: the source checkout's HEAD)")
install(CODE "
set(gui_forms_revision \"${GUI_FORMS_SOURCE_REVISION}\")
if(NOT gui_forms_revision)
  execute_process(COMMAND git -C \"${CMAKE_CURRENT_SOURCE_DIR}\" rev-parse HEAD
                  OUTPUT_VARIABLE gui_forms_revision OUTPUT_STRIP_TRAILING_WHITESPACE
                  RESULT_VARIABLE gui_forms_revision_result ERROR_QUIET)
  if(NOT gui_forms_revision_result EQUAL 0)
    set(gui_forms_revision \"\")
  endif()
endif()
if(gui_forms_revision MATCHES \"^[0-9a-f]+$\")
  string(LENGTH \"\${gui_forms_revision}\" gui_forms_revision_length)
  if(gui_forms_revision_length EQUAL 40)
    file(WRITE \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_DATADIR}/GUIForms/docs/api/REVISION\"
         \"\${gui_forms_revision}\\n\")
  endif()
endif()
")

add_library(GUIForms::Core ALIAS gui_forms_core)
add_library(GUIForms::Controls ALIAS gui_forms_controls)
add_library(GUIForms::Drawing ALIAS gui_drawing_core)
add_library(GUIForms::PlotPrimitives ALIAS gui_forms_plot_primitives)
set_target_properties(gui_forms_core PROPERTIES EXPORT_NAME Core)
set_target_properties(gui_forms_plot_primitives PROPERTIES EXPORT_NAME PlotPrimitives)
set_target_properties(gui_forms_controls PROPERTIES EXPORT_NAME Controls)
set_target_properties(gui_drawing_core PROPERTIES EXPORT_NAME Drawing)

if(GUI_FORMS_BUILD_PREPARED_TEXT)
    install(CODE "message(FATAL_ERROR \"The development prepared-text interface is not admitted for SDK installation\")")
endif()
# The audio loop transport and the text masks install as the AudioLoopTransport
# and TextMasks components (cmake/Audio.cmake, cmake/ApplicationText.cmake),
# with their headers; the main header install below leaves them to those files.
# The core and the controls link the stx package's stx_skia::swizzle privately, so a consumer of
# their static archives links its archive too: it is installed beside them, and GUIFormsConfig
# imports it as stx_skia::swizzle, the name GUIFormsTargets refers to.
install(FILES $<TARGET_FILE:stx_skia::swizzle> DESTINATION ${CMAKE_INSTALL_LIBDIR})
# The core links the stx package's blitters, stx_skia::blit (the shared composite draws through
# them), privately in the same way: installed beside it and imported by GUIFormsConfig.
install(FILES $<TARGET_FILE:stx_skia::blit> DESTINATION ${CMAKE_INSTALL_LIBDIR})
install(TARGETS gui_forms_threading gui_forms_memory gui_forms_core gui_forms_controls gui_drawing_core
        gui_forms_plot_primitives gui_forms_theme_bakes_all gui_forms_application_identity_none
        EXPORT GUIFormsTargets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(DIRECTORY include/gui_forms
        DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
        PATTERN "prepared_text.hpp" EXCLUDE
        PATTERN "prepared_text" EXCLUDE
        PATTERN "text_mask.hpp" EXCLUDE
        PATTERN "text_mask" EXCLUDE
        PATTERN "loop_transport" EXCLUDE)
# The full consumer-macro shield, generated into the build tree and installed
# beside these headers (cmake/ConsumerShield.cmake).
include(cmake/ConsumerShield.cmake)
install(EXPORT GUIFormsTargets
        FILE GUIFormsTargets.cmake
        NAMESPACE GUIForms::
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/GUIForms)
# `import gui_forms;` (cmake/Module.cmake), when GUI_FORMS_BUILD_MODULE is ON.
include(cmake/Module.cmake)
# The swap kernel's archive name, which GUIFormsConfig imports (the package
# was built in one configuration, so the first one it lists is the one).
get_target_property(gui_forms_swizzle_configurations stx_skia::swizzle IMPORTED_CONFIGURATIONS)
list(GET gui_forms_swizzle_configurations 0 gui_forms_swizzle_configuration)
get_target_property(gui_forms_swizzle_archive stx_skia::swizzle IMPORTED_LOCATION_${gui_forms_swizzle_configuration})
get_filename_component(GUI_FORMS_SWIZZLE_ARCHIVE_NAME "${gui_forms_swizzle_archive}" NAME)
get_target_property(gui_forms_blit_configurations stx_skia::blit IMPORTED_CONFIGURATIONS)
list(GET gui_forms_blit_configurations 0 gui_forms_blit_configuration)
get_target_property(gui_forms_blit_archive stx_skia::blit IMPORTED_LOCATION_${gui_forms_blit_configuration})
get_filename_component(GUI_FORMS_BLIT_ARCHIVE_NAME "${gui_forms_blit_archive}" NAME)
configure_package_config_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/cmake/GUIFormsConfig.cmake.in
    ${CMAKE_CURRENT_BINARY_DIR}/GUIFormsConfig.cmake
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/GUIForms)
write_basic_package_version_file(
    ${CMAKE_CURRENT_BINARY_DIR}/GUIFormsConfigVersion.cmake
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMinorVersion)
install(FILES
        ${CMAKE_CURRENT_BINARY_DIR}/GUIFormsConfig.cmake
        ${CMAKE_CURRENT_BINARY_DIR}/GUIFormsConfigVersion.cmake
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/GUIForms)

if(GUI_FORMS_ENABLE_SKIA)
    add_library(gui_forms_skia STATIC
        src/render/skia/raster/skia_raster.cpp
        src/render/skia/raster/skia_splash_bake.cpp
        # Generate's kernels and pool (drawing plan, sub-plan 10), its
        # per-kind routes and kernel draws, and the kernel lab's corpus
        # (frame_routes.hpp, frame_kernel.hpp, frame_corpus.hpp).
        src/render/frame/frame_generate.cpp
        src/render/frame/frame_image_painter.cpp
        src/render/frame/frame_kernel.cpp
        src/render/frame/frame_shadow.cpp
        src/render/frame/frame_corpus.cpp
        src/render/skia/raster/paint_group_generation.cpp
        src/render/skia/raster/paint_product_maker_skia.cpp
        # OffscreenRaster's renderer half (capture/offscreen_raster); its
        # font lookup half is src/runtime/offscreen, in the application.
        src/render/skia/offscreen/offscreen_raster.cpp
    )
    target_include_directories(gui_forms_skia
        PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src/render/skia/raster
    )
    target_link_libraries(gui_forms_skia
        PUBLIC gui_forms_core
        PRIVATE stx_skia::stx_skia
    )
    # ADR-004: the Skia painter draws text only through the shared text
    # engine; Skia itself has no font backend.
    target_link_libraries(gui_forms_skia PRIVATE gui_forms_text_engine)
    if(TARGET gui_forms_prepared_text_impl)
        target_sources(gui_forms_skia PRIVATE
            src/render/skia/raster/prepared_skia_frame.cpp)
        target_link_libraries(gui_forms_skia PRIVATE gui_forms_prepared_text_impl)
        # Public so that every includer of skia_raster.hpp (the hosts,
        # Application, the raster tests) sees the same SkiaRaster class.
        target_compile_definitions(gui_forms_skia PUBLIC
            $<BUILD_INTERFACE:GUI_FORMS_PREPARED_TEXT>)
    endif()
    if(APPLE)
        find_library(GUI_FORMS_COREFOUNDATION CoreFoundation REQUIRED)
        find_library(GUI_FORMS_COREGRAPHICS CoreGraphics REQUIRED)
        find_library(GUI_FORMS_CORETEXT CoreText REQUIRED)
        target_link_libraries(gui_forms_skia PRIVATE
            ${GUI_FORMS_COREFOUNDATION}
            ${GUI_FORMS_COREGRAPHICS}
        )
    endif()

    # The drawing executor and the raster both GUI.Drawing raster entries
    # share: the per-thread state (drawing_raster_state.cpp) and the C++
    # seam's execute_recorder (drawing/recorder_raster/recorder_raster.hpp),
    # which the C ABI's raster service calls too. C++ programs take it in
    # the Application archive; the C ABI library links it once.
    add_library(gui_drawing_skia STATIC
        src/render/skia/executor/skia_executor.cpp
        src/render/skia/executor/drawing_raster_state.cpp
        src/render/skia/executor/recorder_raster.cpp
        src/render/skia/executor/shaded_triangle_raster.cpp
    )
    # The installed-face probes are not compiled in a high-integrity build
    # (cmake/HighIntegrity.cmake), whose faces all come from the font pack.
    if(GUI_FORMS_HIGH_INTEGRITY)
    elseif(APPLE)
        # Finds installed families nobody registered (ADR-004 phase 7).
        # CoreText types stay in src/surface/macos/.
        target_sources(gui_drawing_skia PRIVATE
            src/surface/macos/fonts/core_text_font_bytes.cpp)
    elseif(WIN32)
        # The same through GDI and the registry, kept with the Windows host
        # (Win32 types stay in src/surface/windows/).
        target_sources(gui_drawing_skia PRIVATE src/surface/windows/fonts/gdi_font_bytes.cpp)
        set_source_files_properties(src/surface/windows/fonts/gdi_font_bytes.cpp PROPERTIES
            COMPILE_DEFINITIONS "${GUI_FORMS_WINDOWS_DEFINITIONS}")
    endif()
    target_include_directories(gui_drawing_skia
        PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src/render/skia/executor
    )
    # ADR-004: the C drawing API draws text with the shared text engine and
    # compositor; STXlib's font reader chooses a collection's face by family
    # and weight.
    target_link_libraries(gui_drawing_skia
        PUBLIC gui_drawing_core
        PRIVATE
            stxlib::boundary
            stxlib::state
            gui_forms_text_engine
            gui_forms_core
            stxlib::algorithms
            stx_skia::stx_skia
    )
    if(APPLE)
        target_link_libraries(gui_drawing_skia PRIVATE
            ${GUI_FORMS_COREFOUNDATION}
            ${GUI_FORMS_COREGRAPHICS}
            ${GUI_FORMS_CORETEXT}
        )
    endif()

    # The lamps' and lit keys' baker (skeudoindustrial surfaces), ported from
    # the industrial-surfaces study: an offline tool the integrator runs to
    # make the light-plane bakes, its legends drawn by GUI.Drawing's text
    # engine in the bundled Portsmouth Mono (gui_forms_lamp_keys_legend_tests).
    # The executor decodes GUI.Drawing's bundled faces from Core's font pack into sealed pages
    # (SkiaExecutor::register_bundled_typeface); a program that links gui_drawing_skia without
    # a host also takes the platform's sealed pages. They stay out of gui_drawing_skia itself,
    # which the Windows Application library links whole beside the host's copy.
    add_executable(gui_forms_lamp_keys tools/industrial_surfaces/lamp_keys.cpp
        $<TARGET_OBJECTS:gui_forms_sealed_pages_objects>)
    # The legend face comes from the embedded font pack, so the baker runs
    # on any machine (a path into this checkout ran only where it was built).
    target_link_libraries(gui_forms_lamp_keys PRIVATE gui_drawing_skia gui_forms_core)

    # Re-runs the baker and stores its bakes as the library ships them
    # (owner, 2026-11-22: the baker must be re-runnable): the dialog keys
    # at 240 pixels and the indicator jewels at 112, as float planes in the
    # build tree, then tools/industrial_surfaces/pack_light_planes.py packs
    # them into assets/light_planes/*.gflp, which the build embeds
    # (cmake/GUIFormsThemeBakes.cmake) and the checkout commits. Not part of
    # ALL: a bake takes about a CPU second a key. `check` prints the
    # CIEDE2000 between each store and its float bake.
    # A cross build bakes with the host's baker (cmake/HostTools.cmake);
    # without one it has no gui_forms_light_planes target, and says so.
    find_package(Python3 COMPONENTS Interpreter QUIET)
    gui_forms_host_tool_for(_gf_lamp_keys gui_forms_lamp_keys OPTIONAL)
    if(NOT _gf_lamp_keys)
        message(STATUS "GUI.Forms: no gui_forms_light_planes target (no gui_forms_lamp_keys in "
                       "GUI_FORMS_HOST_TOOLS_DIR); the shipped bakes in assets/light_planes are embedded as always")
    elseif(Python3_Interpreter_FOUND)
        set(_gf_bakes ${CMAKE_CURRENT_BINARY_DIR}/light_plane_bakes)
        add_custom_target(gui_forms_light_planes
            COMMAND ${CMAKE_COMMAND} -E make_directory ${_gf_bakes}
            COMMAND ${_gf_lamp_keys} ${_gf_bakes} 240 dialog
            COMMAND ${_gf_lamp_keys} ${_gf_bakes} 112 indicator
            COMMAND ${_gf_lamp_keys} ${_gf_bakes} 240 lit
            COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/tools/industrial_surfaces/pack_light_planes.py
                pack ${_gf_bakes} ${CMAKE_CURRENT_SOURCE_DIR}/assets/light_planes
            COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/tools/industrial_surfaces/pack_light_planes.py
                check ${_gf_bakes} ${CMAKE_CURRENT_SOURCE_DIR}/assets/light_planes
            DEPENDS ${_gf_lamp_keys}
            COMMENT "Baking the lamps and lit keys and packing them into assets/light_planes"
            VERBATIM)
    endif()

    # The GUI.Drawing raster: its objects ship inside the C ABI library
    # (cmake/CAbi.cmake), whose drawing table's raster_initialize installs
    # it, and hold the drawing executor, the text engine and the Skia
    # derivative once, with the rest of the engine. The static archive made
    # of them is for the in-tree tests; it defines the raster installer the
    # drawing archive calls, so a test lists gui_drawing_c_api before it.
    add_library(gui_drawing_raster_c_api_objects OBJECT
        src/abi/drawing_skia_c_api.cpp
    )
    target_include_directories(gui_drawing_raster_c_api_objects PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${CMAKE_CURRENT_SOURCE_DIR}/src/render/skia/executor
    )
    target_link_libraries(gui_drawing_raster_c_api_objects PRIVATE gui_drawing_skia gui_drawing_c_api_objects)
    # The thread's executor and font registrations are an STXlib thread
    # record (stxlib/thread_records.hpp).
    target_link_libraries(gui_drawing_raster_c_api_objects PRIVATE stxlib::boundary stxlib::state)
    set_target_properties(gui_drawing_raster_c_api_objects PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN YES
        POSITION_INDEPENDENT_CODE ON
    )
    add_library(gui_drawing_raster_c_api STATIC
        $<TARGET_OBJECTS:gui_drawing_raster_c_api_objects>
        $<TARGET_OBJECTS:gui_forms_sealed_pages_objects>)
    target_link_libraries(gui_drawing_raster_c_api PUBLIC gui_drawing_skia gui_drawing_c_api)
    if(WIN32)
        target_link_libraries(gui_drawing_raster_c_api PUBLIC advapi32)
    endif()
    target_include_directories(gui_drawing_raster_c_api INTERFACE
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    )
    set_target_properties(gui_drawing_raster_c_api PROPERTIES LINKER_LANGUAGE CXX)
    # The licences of the faces the substitution table names, and the
    # attribution, in the fonts directory beside the module that holds
    # the raster (stage F): the C ABI library once installed
    # (cmake/CAbi.cmake), the test program in the build. The faces themselves
    # come from Core's embedded font pack (font pack stage 4), so none is
    # copied.
    set(gui_drawing_raster_fonts
        ${GUI_FORMS_SUBSTITUTION_FONT_LICENCES}
        ATTRIBUTION.md)
    list(TRANSFORM gui_drawing_raster_fonts PREPEND ${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/)
endif()

if(GUI_FORMS_ENABLE_MACOS_HOST)
    enable_language(OBJCXX)
    find_library(GUI_FORMS_APPKIT AppKit REQUIRED)
    find_library(GUI_FORMS_QUARTZCORE QuartzCore REQUIRED)
    find_library(GUI_FORMS_COREGRAPHICS CoreGraphics REQUIRED)
    find_library(GUI_FORMS_UNIFORMTYPEIDENTIFIERS UniformTypeIdentifiers REQUIRED)
    find_library(GUI_FORMS_COREFOUNDATION CoreFoundation REQUIRED)
    # The touch screen's own reports (IOHIDManager; macos_touch_source.mm).
    find_library(GUI_FORMS_IOKIT IOKit REQUIRED)
    # Desktop notifications (UNUserNotificationCenter), which a
    # high-integrity build does not compile or link (cmake/HighIntegrity.cmake).
    set(_gf_user_notifications "")
    if(NOT GUI_FORMS_HIGH_INTEGRITY)
        find_library(GUI_FORMS_USERNOTIFICATIONS UserNotifications REQUIRED)
        set(_gf_user_notifications ${GUI_FORMS_USERNOTIFICATIONS})
    endif()
    # The host's sources (cmake/MacosHostSources.cmake), shared with a guest
    # module's own copy (cmake/Guest.cmake).
    include(cmake/MacosHostSources.cmake)
    add_library(gui_forms_host_macos STATIC
        ${GUI_FORMS_MACOS_HOST_SOURCES}
        $<TARGET_OBJECTS:gui_forms_sealed_pages_objects>
    )
    target_include_directories(gui_forms_host_macos PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/src/host/macos
    )
    target_compile_options(gui_forms_host_macos PRIVATE -fobjc-arc)
    if(GUI_FORMS_MACOS_PRIVATE_CORNER_RADIUS AND NOT GUI_FORMS_HIGH_INTEGRITY)
        target_compile_definitions(gui_forms_host_macos PRIVATE GUI_FORMS_MACOS_PRIVATE_CORNER_RADIUS=1)
    endif()
    target_link_libraries(gui_forms_host_macos
        PUBLIC gui_forms_core gui_forms_skia
        PRIVATE ${GUI_FORMS_APPKIT} ${GUI_FORMS_QUARTZCORE}
                ${GUI_FORMS_COREGRAPHICS}
                ${GUI_FORMS_UNIFORMTYPEIDENTIFIERS}
                ${GUI_FORMS_COREFOUNDATION}
                ${GUI_FORMS_IOKIT}
                ${_gf_user_notifications}
    )

    # The Application library (gui_forms_application_library above): the
    # runtime's sources in a static archive, and the engine's archives linked
    # whole into the consumer, a program or the C ABI library.
    add_library(gui_forms_application STATIC
        src/runtime/application_bundle.cpp
        src/runtime/application/application.cpp
        src/runtime/offscreen/offscreen_raster_create.cpp
        src/runtime/stxlib_state_probe.cpp
    )
    add_library(GUIForms::Application ALIAS gui_forms_application)
    set_target_properties(gui_forms_application PROPERTIES
        EXPORT_NAME Application
        OUTPUT_NAME gui_forms_application
    )
    target_include_directories(gui_forms_application PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    )
    target_compile_features(gui_forms_application PUBLIC cxx_std_20)
    target_compile_definitions(gui_forms_application PRIVATE
        GUI_FORMS_APPLICATION_MACOS=1 GUI_FORMS_APPLICATION_SKIA=1)
    set(_gf_application_archives gui_forms_core gui_drawing_core gui_drawing_skia gui_forms_controls
        gui_forms_skia gui_forms_host_macos)
    set(_gf_application_libraries)
    if(TARGET gui_forms_text_engine)
        list(APPEND _gf_application_archives gui_forms_text_engine)
    endif()
    set(GUI_FORMS_APPLICATION_SYSTEM_LIBRARIES ${GUI_FORMS_APPKIT} ${GUI_FORMS_QUARTZCORE}
        ${GUI_FORMS_COREGRAPHICS} ${GUI_FORMS_UNIFORMTYPEIDENTIFIERS} ${GUI_FORMS_COREFOUNDATION}
        ${GUI_FORMS_IOKIT} ${_gf_user_notifications})
    gui_forms_application_library(gui_forms_application
        ARCHIVES ${_gf_application_archives}
        LIBRARIES ${_gf_application_libraries} ${GUI_FORMS_APPLICATION_SYSTEM_LIBRARIES})
    gui_forms_install_bundled_fonts()
endif()

if(GUI_FORMS_ENABLE_LINUX_HOST)
    # FreeBSD runs the same X11 host: XInput 2 over evdev (xf86-input-libinput),
    # no xdg-desktop-portal (the dialogs fall back as on a desktop without one) and
    # the accessibility bus where at-spi2 is installed. Its sysroot must carry the
    # X11, ATK and GIO packages; the appliance's base has none, so FreeBSD builds
    # leave the host off until a sysroot with them is pinned (toolkit_configure.py).
    if(NOT (CMAKE_SYSTEM_NAME STREQUAL "Linux" OR CMAKE_SYSTEM_NAME STREQUAL "FreeBSD") OR NOT GUI_FORMS_ENABLE_SKIA)
        message(FATAL_ERROR "The X11 host requires Linux or FreeBSD and the private CPU Skia adapter")
    endif()
    find_package(X11 REQUIRED)
    find_package(PkgConfig REQUIRED)
    # The accessibility bridge (src/surface/linux/accessibility/
    # linux_accessibility.hpp): atk, ATK with GNOME's atk-bridge; or atspi,
    # GUI.Forms' own AT-SPI bridge on STXlib's D-Bus client (stxlib::dbus),
    # with no ATK. ATK stays the default until client walks match on both.
    set(GUI_FORMS_LINUX_ACCESSIBILITY "atk" CACHE STRING "The Linux host's accessibility bridge: atk or atspi")
    set_property(CACHE GUI_FORMS_LINUX_ACCESSIBILITY PROPERTY STRINGS atk atspi)
    if(NOT GUI_FORMS_LINUX_ACCESSIBILITY STREQUAL "atk" AND NOT GUI_FORMS_LINUX_ACCESSIBILITY STREQUAL "atspi")
        message(FATAL_ERROR "GUI_FORMS_LINUX_ACCESSIBILITY must be atk or atspi, not '${GUI_FORMS_LINUX_ACCESSIBILITY}'")
    endif()
    if(GUI_FORMS_LINUX_ACCESSIBILITY STREQUAL "atspi" AND NOT TARGET stxlib::dbus)
        message(FATAL_ERROR "GUI_FORMS_LINUX_ACCESSIBILITY=atspi needs STXlib's stxlib::dbus target "
                            "(stx cmake/Stxlib.cmake exports it from an STXlib that has stx_dbus)")
    endif()
    # The pkg-config modules the host links: gio always (desktop
    # notifications, and the GLib main context the host waits on), ATK and
    # its bridge only for the atk bridge. The target keeps its name for both,
    # so the installed package and the tests name one target.
    if(GUI_FORMS_LINUX_ACCESSIBILITY STREQUAL "atk")
        set(GUI_FORMS_LINUX_PKG_MODULES atk atk-bridge-2.0 gio-2.0)
    else()
        set(GUI_FORMS_LINUX_PKG_MODULES gio-2.0)
    endif()
    pkg_check_modules(GUI_FORMS_ATK REQUIRED IMPORTED_TARGET ${GUI_FORMS_LINUX_PKG_MODULES})
    # pkg-config implementations order the libraries differently, and the
    # program lists them in link order: one order for every build machine.
    get_target_property(GUI_FORMS_ATK_LIBRARIES PkgConfig::GUI_FORMS_ATK INTERFACE_LINK_LIBRARIES)
    list(SORT GUI_FORMS_ATK_LIBRARIES)
    set_target_properties(PkgConfig::GUI_FORMS_ATK PROPERTIES INTERFACE_LINK_LIBRARIES "${GUI_FORMS_ATK_LIBRARIES}")
    if(TARGET X11::Xcursor)
        set(GUI_FORMS_XCURSOR_AVAILABLE ON)
    endif()
    # Stage T5 (owner decision T5-Q9): XFixes follows the compositing
    # manager's selection and XRender names the ARGB visual's alpha.
    if(NOT TARGET X11::Xfixes OR NOT TARGET X11::Xrender)
        message(FATAL_ERROR "The Linux X11 host requires libXfixes and libXrender")
    endif()
    add_library(gui_forms_host_linux STATIC
        src/surface/linux/application/linux_host.cpp
        src/surface/linux/application/linux_identity_icon.cpp
        $<TARGET_OBJECTS:gui_forms_sealed_pages_objects>
        src/surface/linux/application/x11_windowing.cpp
        src/surface/linux/application/x11_shm_present.cpp
        src/host/linux/settings/xsettings_parse.cpp
        src/host/linux/frame_sync/x11_frame_sync.cpp
        src/host/linux/locale/strftime_date_pattern.cpp
        src/host/linux/application/linux_input_rules.cpp
        src/host/touch/touch_contact_rules.cpp
        src/surface/linux/settings/xsettings_watch.cpp
        src/surface/linux/application/linux_event_wait.cpp
        src/surface/linux/services/linux_services.cpp
        src/surface/linux/services/linux_printing.cpp
        src/surface/linux/services/x11_foreign_window.cpp
        src/surface/linux/services/x11_tray_icons.cpp
        # XDND drops: not compiled in a high-integrity build (cmake/HighIntegrity.cmake).
        $<$<NOT:$<BOOL:${GUI_FORMS_HIGH_INTEGRITY}>>:src/surface/linux/services/linux_drag_drop.cpp>
        # Desktop notifications (D-Bus): not compiled in a high-integrity build.
        $<$<NOT:$<BOOL:${GUI_FORMS_HIGH_INTEGRITY}>>:src/surface/linux/services/linux_desktop_notifications.cpp>
        src/surface/linux/services/linux_dialogs.cpp
        src/surface/linux/compositor/x11_compositor.cpp)
    # The guest's X11 host (cmake/Guest.cmake).
    if(GUI_FORMS_GUEST)
        target_sources(gui_forms_host_linux PRIVATE src/surface/linux/application/linux_guest.cpp)
    endif()
    # The environment's POSIX locale (LC_ALL, LC_TIME, LANG), which a
    # high-integrity build does not read (cmake/HighIntegrity.cmake).
    if(NOT GUI_FORMS_HIGH_INTEGRITY)
        target_sources(gui_forms_host_linux PRIVATE src/surface/linux/locale/posix_locale.cpp)
    endif()
    if(GUI_FORMS_LINUX_ACCESSIBILITY STREQUAL "atk")
        target_sources(gui_forms_host_linux PRIVATE src/surface/linux/accessibility/linux_accessibility.cpp)
    else()
        target_sources(gui_forms_host_linux PRIVATE
            src/host/linux/accessibility/atspi_mapping.cpp
            src/surface/linux/accessibility/atspi_bridge.cpp)
        target_compile_definitions(gui_forms_host_linux PRIVATE GUI_FORMS_LINUX_ACCESSIBILITY_ATSPI=1)
    endif()
    # The session bus through STXlib's own D-Bus client: the desktop
    # portal's appearance (high contrast, color scheme, reduced motion) and
    # the accessibility status (an assistive technology attached). Without
    # stxlib::dbus (an STXlib before stx_dbus) the host reads neither.
    if(TARGET stxlib::dbus)
        target_sources(gui_forms_host_linux PRIVATE
            src/host/linux/settings/desktop_bus_parse.cpp
            src/surface/linux/services/linux_desktop_bus.cpp
            src/surface/linux/settings/desktop_bus_watch.cpp)
        # A guest's file-open chooser: the XDG desktop portal's
        # (cmake/Guest.cmake).
        if(GUI_FORMS_GUEST)
            target_sources(gui_forms_host_linux PRIVATE
                src/host/linux/services/portal_file_chooser_parse.cpp
                src/surface/linux/services/linux_portal_file_chooser.cpp)
        endif()
        target_link_libraries(gui_forms_host_linux PRIVATE stxlib::dbus)
        target_compile_definitions(gui_forms_host_linux PRIVATE GUI_FORMS_LINUX_DBUS=1)
    endif()
    set_target_properties(gui_forms_host_linux PROPERTIES POSITION_INDEPENDENT_CODE ON)
    target_link_libraries(gui_forms_host_linux PUBLIC gui_forms_core gui_forms_controls gui_forms_skia
        PRIVATE X11::X11 X11::Xfixes X11::Xrender PkgConfig::GUI_FORMS_ATK
        # dladdr, for the fonts beside the GUI.Forms library (glibc before 2.34 keeps it in libdl).
        ${CMAKE_DL_LIBS})
    if(GUI_FORMS_XCURSOR_AVAILABLE)
        target_link_libraries(gui_forms_host_linux PUBLIC X11::Xcursor)
        target_compile_definitions(gui_forms_host_linux PRIVATE GUI_FORMS_HAS_XCURSOR=1)
    endif()
    # Audit N66: RandR 1.5 lists the monitors where libXrandr is present;
    # without it the host reports the default screen as one monitor.
    if(TARGET X11::Xrandr)
        target_link_libraries(gui_forms_host_linux PUBLIC X11::Xrandr)
        target_compile_definitions(gui_forms_host_linux PRIVATE GUI_FORMS_HAVE_XRANDR=1)
    endif()
    # Audit G4/N67: MIT-SHM presentation where libXext is present; without
    # it every present uses XPutImage.
    # The compositor's frame timings (_NET_WM_FRAME_TIMINGS) need XSync
    # counters, also in libXext; without it the window offers no
    # _NET_WM_SYNC_REQUEST and keeps Present's and RandR's timing.
    if(TARGET X11::Xext)
        target_link_libraries(gui_forms_host_linux PUBLIC X11::Xext)
        target_compile_definitions(gui_forms_host_linux PRIVATE GUI_FORMS_HAVE_XSHM=1 GUI_FORMS_HAVE_XSYNC=1)
    endif()
    # Relative pointer mode (cp34): XI 2 raw motion where libXi is present;
    # without it the host reports no relative_pointer or raw_pointer_motion.
    if(TARGET X11::Xi)
        target_link_libraries(gui_forms_host_linux PUBLIC X11::Xi)
        target_compile_definitions(gui_forms_host_linux PRIVATE GUI_FORMS_HAVE_XI2=1)
    endif()
    add_library(gui_forms_application STATIC src/runtime/application_bundle.cpp src/runtime/application/application.cpp
        src/runtime/offscreen/offscreen_raster_create.cpp src/runtime/stxlib_state_probe.cpp)
    add_library(GUIForms::Application ALIAS gui_forms_application)
    set_target_properties(gui_forms_application PROPERTIES EXPORT_NAME Application OUTPUT_NAME gui_forms_application)
    target_include_directories(gui_forms_application PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
    target_compile_definitions(gui_forms_application PRIVATE
        GUI_FORMS_APPLICATION_LINUX=1 GUI_FORMS_APPLICATION_SKIA=1)
    set(_gf_application_archives gui_forms_core gui_drawing_core gui_drawing_skia gui_forms_controls
        gui_forms_host_linux gui_forms_skia)
    if(GUI_FORMS_ENABLE_FRAMEBUFFER_HOST)
        # The framebuffer host, chosen at run time (GUI_FORMS_HOST=framebuffer).
        target_compile_definitions(gui_forms_application PRIVATE GUI_FORMS_APPLICATION_FRAMEBUFFER=1)
        # Its window manager comes with it; the touch rules are the X11 host's own.
        list(APPEND _gf_application_archives gui_forms_host_surface gui_forms_host_framebuffer)
    endif()
    set(_gf_application_libraries)
    if(TARGET gui_forms_text_engine)
        list(APPEND _gf_application_archives gui_forms_text_engine)
    endif()
    # The host's system libraries, which the installed package names again
    # (cmake/ApplicationPackage.cmake).
    set(GUI_FORMS_APPLICATION_SYSTEM_LIBRARIES X11::X11 X11::Xfixes X11::Xrender PkgConfig::GUI_FORMS_ATK ${CMAKE_DL_LIBS})
    foreach(_gf_x11 IN ITEMS Xcursor Xrandr Xext Xi)
        if(TARGET X11::${_gf_x11})
            list(APPEND GUI_FORMS_APPLICATION_SYSTEM_LIBRARIES X11::${_gf_x11})
        endif()
    endforeach()
    gui_forms_application_library(gui_forms_application
        ARCHIVES ${_gf_application_archives}
        LIBRARIES ${_gf_application_libraries} ${GUI_FORMS_APPLICATION_SYSTEM_LIBRARIES})
    gui_forms_install_bundled_fonts()
endif()

if(GUI_FORMS_ENABLE_SKIA)
    # GUI.Forms' own window manager for hosts with one surface (owner
    # decision, 2026-11-15): the browser now, a framebuffer appliance later.
    # Portable C++ over the CPU Skia raster; the hosts supply a surface,
    # input records and a present call (docs/user/the-window-manager.md).
    add_library(gui_forms_host_surface STATIC
        src/host/surface/compose/surface_compose.cpp
        src/host/surface/desk/surface_desk.cpp
        src/host/surface/input/surface_input.cpp
        src/host/surface/manager/surface_capsule_wiring.cpp
        src/host/surface/manager/surface_manager.cpp
        src/host/surface/manager/surface_windowing.cpp
        src/host/surface/manager/surface_services.cpp
        src/host/surface/manager/surface_dialogs.cpp)
    # The touch rules (src/host/touch) the manager runs for a touch screen's
    # contacts. The native hosts compile them into their own archives; this
    # one is ordinary, so a program whose host has them takes nothing of it,
    # and the others (the browser, the framebuffer, the tests) take it.
    add_library(gui_forms_touch_rules STATIC src/host/touch/touch_contact_rules.cpp)
    target_link_libraries(gui_forms_touch_rules PUBLIC gui_forms_core)
    target_link_libraries(gui_forms_host_surface PUBLIC gui_forms_core gui_forms_controls gui_forms_skia
        gui_forms_touch_rules)
endif()

if(GUI_FORMS_ENABLE_FRAMEBUFFER_HOST)
    if(NOT (CMAKE_SYSTEM_NAME STREQUAL "Linux" OR CMAKE_SYSTEM_NAME STREQUAL "FreeBSD") OR NOT GUI_FORMS_ENABLE_SKIA)
        message(FATAL_ERROR "The framebuffer host requires Linux or FreeBSD and the private CPU Skia adapter")
    endif()
    add_library(gui_forms_host_framebuffer STATIC src/host/framebuffer/framebuffer_host.cpp)
    target_link_libraries(gui_forms_host_framebuffer PUBLIC gui_forms_host_surface gui_forms_core gui_forms_controls
        gui_forms_skia PRIVATE stxlib::boundary stxlib::state)
    set_target_properties(gui_forms_host_framebuffer PROPERTIES POSITION_INDEPENDENT_CODE ON)
    if(NOT GUI_FORMS_ENABLE_LINUX_HOST)
        # The framebuffer is the Application's only host: it carries what a
        # native host provides (the fonts' lookup, the sealed font pages).
        target_sources(gui_forms_host_framebuffer PRIVATE src/host/framebuffer/framebuffer_platform.cpp
            $<TARGET_OBJECTS:gui_forms_sealed_pages_objects>)
        add_library(gui_forms_application STATIC src/runtime/application_bundle.cpp
            src/runtime/application/application.cpp src/runtime/offscreen/offscreen_raster_create.cpp
            src/runtime/stxlib_state_probe.cpp)
        add_library(GUIForms::Application ALIAS gui_forms_application)
        set_target_properties(gui_forms_application PROPERTIES EXPORT_NAME Application OUTPUT_NAME gui_forms_application)
        target_include_directories(gui_forms_application PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
        target_compile_definitions(gui_forms_application PRIVATE GUI_FORMS_APPLICATION_FRAMEBUFFER=1
            GUI_FORMS_APPLICATION_FRAMEBUFFER_ONLY=1 GUI_FORMS_APPLICATION_SKIA=1)
        set(_gf_application_archives gui_forms_core gui_drawing_core gui_drawing_skia gui_forms_controls
            gui_forms_host_surface gui_forms_touch_rules
            gui_forms_host_framebuffer gui_forms_skia)
        if(TARGET gui_forms_text_engine)
            list(APPEND _gf_application_archives gui_forms_text_engine)
        endif()
        set(GUI_FORMS_APPLICATION_SYSTEM_LIBRARIES ${CMAKE_DL_LIBS})
        gui_forms_application_library(gui_forms_application
            ARCHIVES ${_gf_application_archives} LIBRARIES ${GUI_FORMS_APPLICATION_SYSTEM_LIBRARIES})
        gui_forms_install_bundled_fonts()
    endif()
endif()

# The Haiku host (src/host/haiku): the window manager in one Application Kit
# window, the Application's only host on Haiku. Cross-built on the Linux
# build host (cmake/llvm-haiku.cmake).
if(CMAKE_SYSTEM_NAME STREQUAL "Haiku")
    if(NOT GUI_FORMS_ENABLE_SKIA)
        message(FATAL_ERROR "The Haiku host requires the private CPU Skia adapter")
    endif()
    # framebuffer_platform.cpp is the bundled fonts' lookup every host
    # without a native one carries (GUI_FORMS_FONT_DIR, then the source
    # tree), shared with the framebuffer host.
    add_library(gui_forms_host_haiku STATIC src/host/haiku/haiku_host.cpp
        src/host/framebuffer/framebuffer_platform.cpp $<TARGET_OBJECTS:gui_forms_sealed_pages_objects>)
    target_link_libraries(gui_forms_host_haiku PUBLIC gui_forms_host_surface gui_forms_core gui_forms_controls
        gui_forms_skia PRIVATE stxlib::boundary stxlib::state)
    set_target_properties(gui_forms_host_haiku PROPERTIES POSITION_INDEPENDENT_CODE ON)
    add_library(gui_forms_application STATIC src/runtime/application_bundle.cpp
        src/runtime/application/application.cpp src/runtime/offscreen/offscreen_raster_create.cpp
        src/runtime/stxlib_state_probe.cpp)
    add_library(GUIForms::Application ALIAS gui_forms_application)
    set_target_properties(gui_forms_application PROPERTIES EXPORT_NAME Application OUTPUT_NAME gui_forms_application)
    target_include_directories(gui_forms_application PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
    target_compile_definitions(gui_forms_application PRIVATE GUI_FORMS_APPLICATION_HAIKU=1
        GUI_FORMS_APPLICATION_SKIA=1)
    set(_gf_application_archives gui_forms_core gui_drawing_core gui_drawing_skia gui_forms_controls
        gui_forms_host_surface gui_forms_touch_rules gui_forms_host_haiku gui_forms_skia)
    if(TARGET gui_forms_text_engine)
        list(APPEND _gf_application_archives gui_forms_text_engine)
    endif()
    # libbe: the Application and Interface Kits.
    set(GUI_FORMS_APPLICATION_SYSTEM_LIBRARIES be)
    gui_forms_application_library(gui_forms_application
        ARCHIVES ${_gf_application_archives} LIBRARIES ${GUI_FORMS_APPLICATION_SYSTEM_LIBRARIES})
    gui_forms_install_bundled_fonts()
endif()

if(GUI_FORMS_ENABLE_WEB_HOST)
    if(NOT EMSCRIPTEN OR NOT GUI_FORMS_ENABLE_SKIA)
        message(FATAL_ERROR "The browser host requires the Emscripten toolchain (cmake/emscripten.cmake) and the private CPU Skia adapter")
    endif()
    add_library(gui_forms_host_web STATIC
        src/surface/web/application/web_host.cpp
        src/host/web/application/web_dialog_rules.cpp
        src/host/web/input/web_input_rules.cpp
        src/host/web/page/web_present.cpp
        src/surface/web/page/web_page_exports.cpp
        $<TARGET_OBJECTS:gui_forms_sealed_pages_objects>)
    target_link_libraries(gui_forms_host_web PUBLIC gui_forms_host_surface gui_forms_core gui_forms_controls gui_forms_skia)
    if(GUI_FORMS_WEB_STATIC)
        # The static build (cmake/WebStatic.cmake): the page's one thread runs
        # the program in turns, each window in a page element, and the linear
        # memory is fixed. Programs add only their file-system settings.
        target_sources(gui_forms_host_web PRIVATE src/surface/web/application/web_region_host.cpp)
        target_compile_definitions(gui_forms_host_web PRIVATE GUI_FORMS_WEB_STATIC=1)
        set(GUI_FORMS_WEB_HOST_LIBRARY ${CMAKE_CURRENT_SOURCE_DIR}/src/surface/web/page/web_region_host.js)
        target_link_options(gui_forms_host_web INTERFACE "SHELL:--js-library ${GUI_FORMS_WEB_HOST_LIBRARY}")
        set_property(TARGET gui_forms_host_web APPEND PROPERTY INTERFACE_LINK_DEPENDS ${GUI_FORMS_WEB_HOST_LIBRARY})
        target_link_options(gui_forms_host_web INTERFACE
            -sENVIRONMENT=web -sFORCE_FILESYSTEM=1 -sMAX_WEBGL_VERSION=2 -sMIN_WEBGL_VERSION=2
            -sALLOW_MEMORY_GROWTH=0 -sABORTING_MALLOC=1
            -sINITIAL_MEMORY=${GUI_FORMS_WEB_STATIC_LINEAR_BYTES} -sMAXIMUM_MEMORY=${GUI_FORMS_WEB_STATIC_LINEAR_BYTES}
            -sSTACK_SIZE=${GUI_FORMS_WEB_STATIC_STACK_BYTES}
            "SHELL:-sEXPORTED_FUNCTIONS=_main,_malloc,_free"
            "SHELL:-sEXPORTED_RUNTIME_METHODS=FS,UTF8ToString,stringToNewUTF8,HEAPU8,HEAPF64")
    else()
    # The page half, linked into every program that links the host.
    set(GUI_FORMS_WEB_HOST_LIBRARY ${CMAKE_CURRENT_SOURCE_DIR}/src/surface/web/page/web_host.js)
    target_link_options(gui_forms_host_web INTERFACE "SHELL:--js-library ${GUI_FORMS_WEB_HOST_LIBRARY}")
    set_property(TARGET gui_forms_host_web APPEND PROPERTY INTERFACE_LINK_DEPENDS ${GUI_FORMS_WEB_HOST_LIBRARY})
    # The program runs on a worker (the page's main thread keeps the DOM and
    # WebGL2), its loop blocking there as on a desktop. Programs add their
    # memory, pool and file-system settings (src/host/web/README.md).
    target_link_options(gui_forms_host_web INTERFACE
        -pthread -sPROXY_TO_PTHREAD=1 -sENVIRONMENT=web,worker -sFORCE_FILESYSTEM=1 -sMAX_WEBGL_VERSION=2
        -sINVOKE_RUN=0 -lidbfs.js
        "SHELL:-sEXPORTED_FUNCTIONS=_main,_malloc,_free"
        "SHELL:-sEXPORTED_RUNTIME_METHODS=FS,IDBFS,callMain,UTF8ToString,stringToNewUTF8,addRunDependency,removeRunDependency")
    endif()
    # One static library, as on every platform (one module): the
    # Application library links the engine whole into the program.
    add_library(gui_forms_application STATIC src/runtime/application_bundle.cpp src/runtime/application/application.cpp
        src/runtime/offscreen/offscreen_raster_create.cpp)
    add_library(GUIForms::Application ALIAS gui_forms_application)
    set_target_properties(gui_forms_application PROPERTIES EXPORT_NAME Application OUTPUT_NAME gui_forms_application)
    target_include_directories(gui_forms_application PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
    target_compile_definitions(gui_forms_application PRIVATE
        GUI_FORMS_APPLICATION_WEB=1 GUI_FORMS_APPLICATION_SKIA=1)
    if(GUI_FORMS_WEB_STATIC)
        target_compile_definitions(gui_forms_application PRIVATE GUI_FORMS_WEB_STATIC=1)
    endif()
    set(_gf_application_archives gui_forms_core gui_drawing_core gui_drawing_skia gui_forms_controls
        gui_forms_host_surface gui_forms_touch_rules gui_forms_host_web gui_forms_skia)
    set(_gf_application_libraries)
    if(TARGET gui_forms_text_engine)
        list(APPEND _gf_application_archives gui_forms_text_engine)
    endif()
    set(GUI_FORMS_APPLICATION_SYSTEM_LIBRARIES)
    gui_forms_application_library(gui_forms_application
        ARCHIVES ${_gf_application_archives} LIBRARIES ${_gf_application_libraries})
endif()

if(GUI_FORMS_ENABLE_WINDOWS_HOST)
    # Everything of the host but windows_host.cpp, which alone reads the
    # host's build switches (the DIB store, prepared text, the tests' hooks):
    # compiled once for the host and the DIB lifecycle test.
    add_library(gui_forms_windows_host_objects OBJECT
        src/surface/windows/accessibility/windows_accessibility.cpp
        src/surface/windows/accessibility/windows_semantic_source.cpp
        src/surface/windows/accessibility/windows_automation.cpp
        src/surface/windows/accessibility/windows_text_automation.cpp
        src/surface/windows/services/windows_clipboard_image.cpp
        src/surface/windows/services/windows_notify_icons.cpp
        src/surface/windows/services/windows_drag_drop.cpp
        src/surface/windows/services/windows_printing.cpp
        # Toast notifications: not compiled in a high-integrity build.
        $<$<NOT:$<BOOL:${GUI_FORMS_HIGH_INTEGRITY}>>:src/surface/windows/services/windows_toast_notifications.cpp>
        src/surface/windows/locale/windows_date_pattern.cpp
        src/surface/windows/locale/windows_locale.cpp
        src/surface/windows/paint_endpoint/windows_compatibility_paint_endpoint.cpp
        src/surface/windows/compositor/windows_compositor.cpp
        src/surface/windows/display/windows_vblank_clock.cpp
        src/surface/windows/input/windows_direct_manipulation.cpp
        src/host/windows/input/windows_manipulation_rules.cpp
        src/host/touch/touch_contact_rules.cpp
    )
    target_include_directories(gui_forms_windows_host_objects PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/host/windows)
    target_compile_definitions(gui_forms_windows_host_objects PRIVATE ${GUI_FORMS_WINDOWS_DEFINITIONS})
    target_link_libraries(gui_forms_windows_host_objects PRIVATE gui_forms_core gui_forms_skia gui_forms_text_engine)
    set_target_properties(gui_forms_windows_host_objects PROPERTIES POSITION_INDEPENDENT_CODE ON)
    add_library(gui_forms_host_windows STATIC
        src/surface/windows/application/windows_host.cpp
        $<TARGET_OBJECTS:gui_forms_windows_host_objects>
        $<TARGET_OBJECTS:gui_forms_sealed_pages_objects>
    )
    target_include_directories(gui_forms_host_windows PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/src/host/windows
    )
    target_compile_definitions(gui_forms_host_windows PRIVATE
        ${GUI_FORMS_WINDOWS_DEFINITIONS}
    )
    if(GUI_FORMS_WINDOWS_TRANSACTIONAL_DIB)
        target_sources(gui_forms_host_windows PRIVATE
            $<TARGET_OBJECTS:gui_forms_dib_frame_store_objects>)
        target_compile_definitions(gui_forms_host_windows PRIVATE
            GUI_FORMS_WINDOWS_TRANSACTIONAL_DIB=1)
        # With prepared text the window's Skia raster runs its own prepared
        # frames, published into the DIB store after they commit.
        if(TARGET gui_forms_prepared_text_impl)
            target_compile_definitions(gui_forms_host_windows PRIVATE
                GUI_FORMS_WINDOWS_PREPARED_TEXT=1)
        endif()
    endif()
    # Stage SK3: the Win32 host draws with the Skia CPU raster.
    if(NOT TARGET gui_forms_skia)
        message(FATAL_ERROR "The Win32 host requires GUI_FORMS_ENABLE_SKIA (stage SK3)")
    endif()
    target_link_libraries(gui_forms_host_windows
        PUBLIC gui_forms_core gui_forms_skia
        PRIVATE gui_forms_text_engine user32 gdi32 imm32 ole32 oleaut32 oleacc uiautomationcore uuid comdlg32 shell32
    )
    if(WIN32)
        add_library(gui_forms_application STATIC
            src/runtime/application_bundle.cpp
            src/runtime/application/application.cpp
            src/runtime/offscreen/offscreen_raster_create.cpp
            src/runtime/stxlib_state_probe.cpp)
        add_library(GUIForms::Application ALIAS gui_forms_application)
        set_target_properties(gui_forms_application PROPERTIES
            EXPORT_NAME Application OUTPUT_NAME gui_forms_application)
        target_include_directories(gui_forms_application PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
        target_compile_features(gui_forms_application PUBLIC cxx_std_20)
        target_compile_definitions(gui_forms_application PRIVATE
            GUI_FORMS_APPLICATION_WINDOWS=1 GUI_FORMS_APPLICATION_SKIA=1)
        set(GUI_FORMS_APPLICATION_SYSTEM_LIBRARIES
            user32 gdi32 imm32 ole32 oleaut32 oleacc uiautomationcore uuid comdlg32 shell32)
        gui_forms_application_library(gui_forms_application
            ARCHIVES gui_forms_core gui_drawing_core gui_drawing_skia gui_forms_controls gui_forms_host_windows
                     gui_forms_skia gui_forms_text_engine
            LIBRARIES ${GUI_FORMS_APPLICATION_SYSTEM_LIBRARIES})
        gui_forms_install_bundled_fonts()
    endif()
    # The Win32 compatibility shim (src/surface/windows/win32_compat_shim.cpp)
    # is part of the C ABI library on Windows (one module, owner decision
    # 2026-11-15, "Fold it in"): cmake/CAbi.cmake compiles it with the
    # library's objects and exports its Win32 names.
endif()

# The automation core (src/controls/automation; stage G1) in the controls
# library, and its run and MCP transport (src/runtime/automation; stage G2)
# in the Automation archive, which the Application library of every desktop
# host links whole and every desktop host library links: Application::run and
# the hosts' single-window entries (host::run_macos, run_windows, run_linux)
# both start the run, so a program that calls its host directly serves
# --mcp-shared and --mcp-fcfs too (1.0.1: the demonstrators did not).
if(GUI_FORMS_MCP)
    target_sources(gui_forms_controls PRIVATE
        src/controls/automation/control/automation_control.cpp
        src/controls/automation/core/automation_arguments.cpp
        src/controls/automation/core/automation_outline.cpp
        src/controls/automation/core/automation_window_trees.cpp
        src/controls/automation/core/automation_input.cpp
        src/controls/automation/core/automation_reads.cpp
        src/controls/automation/core/automation_core.cpp
        src/controls/automation/core/automation_dialogs.cpp
        src/controls/automation/guest/automation_scope.cpp
        src/controls/automation/guest/guest_automation.cpp
        src/controls/automation/guest/guest_providers.cpp
        src/controls/automation/guest/guest_wire.cpp
        src/controls/automation/model_extensions/model_form_tools.cpp
        src/controls/automation/model_extensions/model_help_tools.cpp
        src/controls/automation/model_extensions/model_inspect_sections.cpp
        src/controls/automation/model_extensions/diagnostic_sections.cpp
        src/controls/automation/console/console_log.cpp
        src/controls/automation/console/console_overlay.cpp
        src/controls/automation/console/console_screen.cpp
        src/controls/automation/presenter/stock_presenter.cpp
        src/controls/automation/help/automation_help.cpp
        src/controls/automation/skills/model_skills.cpp)
    # The help's topics (automation_help.hpp): GUI.Forms' own pages on
    # talking to a program and the user guide's contents, embedded at build
    # time so every program answers `help mcp` with the documentation itself.
    set(_gf_help_dir ${CMAKE_CURRENT_BINARY_DIR}/generated/automation_help)
    set(_gf_help_includes)
    foreach(_gf_help_page IN ITEMS "talk-to-a-program|talk_to_a_program" "index|user_guide_index")
        string(REPLACE "|" ";" _gf_help_pair "${_gf_help_page}")
        list(GET _gf_help_pair 0 _gf_help_source)
        list(GET _gf_help_pair 1 _gf_help_name)
        add_custom_command(
            OUTPUT ${_gf_help_dir}/${_gf_help_name}.inc
            COMMAND ${CMAKE_COMMAND} -E make_directory ${_gf_help_dir}
            COMMAND ${CMAKE_COMMAND}
                -DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}/docs/user/${_gf_help_source}.md
                -DNAME=docs/user/${_gf_help_source}.md
                -DOUTPUT=${_gf_help_dir}/${_gf_help_name}.inc
                -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_text_file.cmake
            DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/docs/user/${_gf_help_source}.md
                ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_text_file.cmake
            COMMENT "Embedding docs/user/${_gf_help_source}.md for the automation's help"
            VERBATIM)
        list(APPEND _gf_help_includes ${_gf_help_dir}/${_gf_help_name}.inc)
    endforeach()
    target_sources(gui_forms_controls PRIVATE ${_gf_help_includes})
    target_include_directories(gui_forms_controls PRIVATE ${_gf_help_dir})
    target_compile_definitions(gui_forms_controls PRIVATE GUI_FORMS_MCP=1)
    # What inspect's versions section names (diagnostic_sections.cpp).
    target_compile_definitions(gui_forms_controls PRIVATE GUI_FORMS_VERSION_STRING="${PROJECT_VERSION}"
                                                          GUI_FORMS_STX_COMMIT="${_gui_stx_commit}")
    if(GUI_FORMS_MCP_TEST_CONTROLS)
        target_compile_definitions(gui_forms_controls PRIVATE GUI_FORMS_MCP_TEST_CONTROLS=1)
    endif()
    if(TARGET gui_forms_application AND NOT GUI_FORMS_HIGH_INTEGRITY)
        # The attach endpoint (MCP 1.0.5, attach_endpoint.hpp): a local
        # endpoint only the user can reach (an AF_UNIX socket on POSIX, a
        # named pipe on Windows), served by STXlib's io loop (in
        # stxlib::boundary), from the platform's own file.
        if(WIN32)
            set(_gf_attach_endpoint src/surface/windows/attach/attach_endpoint_windows.cpp)
        else()
            set(_gf_attach_endpoint src/surface/posix/attach/attach_endpoint_posix.cpp)
        endif()
        add_library(gui_forms_automation STATIC
            src/runtime/automation/automation_run.cpp
            src/runtime/automation/automation_script.cpp
            src/runtime/automation/attach_protocol.cpp
            src/runtime/automation/attach_server.cpp
            ${_gf_attach_endpoint}
            src/runtime/automation/mcp_transport.cpp)
        if(WIN32)
            target_link_libraries(gui_forms_automation PRIVATE advapi32)
        endif()
        target_compile_features(gui_forms_automation PUBLIC cxx_std_20)
        target_link_libraries(gui_forms_automation PUBLIC gui_forms_core gui_forms_controls)
        target_compile_definitions(gui_forms_automation PRIVATE GUI_FORMS_MCP_BUILT=1)
        target_compile_definitions(gui_forms_application PRIVATE GUI_FORMS_MCP_BUILT=1)
        gui_forms_application_add_archives(gui_forms_application gui_forms_automation)
        # A help launch (--mcp-help, --mcp) opens the windows on the headless
        # host before any native host starts (Application::run), so the
        # automation's Application library carries it, for programs and the
        # C ABI library alike.
        gui_forms_application_add_archives(gui_forms_application gui_forms_host_headless)
        foreach(_gf_host IN ITEMS gui_forms_host_macos gui_forms_host_linux gui_forms_host_windows)
            if(TARGET ${_gf_host})
                target_link_libraries(${_gf_host} PRIVATE gui_forms_automation)
                target_compile_definitions(${_gf_host} PRIVATE GUI_FORMS_MCP_BUILT=1)
            endif()
        endforeach()
        if(TARGET stxlib::mcp)
            target_link_libraries(gui_forms_automation PRIVATE stxlib::mcp)
            target_compile_definitions(gui_forms_automation PRIVATE GUI_FORMS_MCP_TRANSPORT=1)
            # gui-forms-attach (tools/attach): a stdio bridge to a running
            # program's socket, for clients that insist on standard input and
            # output (the socket speaks MCP itself). It holds the attach
            # protocol and endpoint and nothing else of the library: those
            # files include only STXlib and the attach header (its io loop
            # comes with stxlib::mcp's stxlib::boundary).
            add_executable(gui_forms_attach tools/attach/gui_forms_attach.cpp
                src/runtime/automation/attach_protocol.cpp ${_gf_attach_endpoint})
            target_compile_features(gui_forms_attach PRIVATE cxx_std_20)
            target_link_libraries(gui_forms_attach PRIVATE stxlib::mcp stxlib::state)
            # The lifetimebound marks (borrow/lifetimebound), a header of macros.
            target_include_directories(gui_forms_attach PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
            if(WIN32)
                target_link_libraries(gui_forms_attach PRIVATE advapi32)
            endif()
            set_target_properties(gui_forms_attach PROPERTIES OUTPUT_NAME gui-forms-attach)
            install(TARGETS gui_forms_attach RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
        else()
            # MCP on with no transport would configure a program whose
            # --mcp-shared only reports that it has none (cp37: the stx package exported no
            # stxlib::mcp, and no build said so). A build that wants no MCP
            # turns GUI_FORMS_MCP off (high-integrity builds have it off).
            message(FATAL_ERROR "GUI_FORMS_MCP is on but STXlib's stxlib::mcp target was not found; "
                                "build stx with stxlib::mcp exported (stx cmake/Stxlib.cmake) or configure "
                                "with -DGUI_FORMS_MCP=OFF")
        endif()
    endif()
else()
    # Guest automation's declarations without the automation: every call
    # answers that this build has none (guest_automation_absent.cpp).
    target_sources(gui_forms_controls PRIVATE src/controls/automation/guest/guest_automation_absent.cpp)
endif()

# Every archive the Application library holds
# whole (gui_forms_application_archive, beside the Threading library; the
# Application library itself is made by gui_forms_application_library in
# each host's block).
foreach(_gf_archive IN ITEMS
        gui_forms_core gui_drawing_core gui_forms_controls gui_forms_plot_primitives
        gui_forms_host_headless gui_forms_text_engine gui_forms_prepared_text_impl
        gui_forms_text_masks_impl gui_forms_sealed_pages_objects gui_forms_dib_frame_store_objects
        gui_forms_skia gui_drawing_skia gui_forms_host_macos gui_forms_host_linux
        gui_forms_windows_host_objects gui_forms_host_windows gui_forms_host_surface gui_forms_host_web
        gui_forms_touch_rules gui_forms_host_framebuffer gui_forms_automation)
    if(TARGET ${_gf_archive})
        gui_forms_application_archive(${_gf_archive})
    endif()
endforeach()

if(GUI_FORMS_BUILD_GALLERY_MODEL)
    # One demonstration program (decision F.1): the registry-driven Gallery.
    # gallery_pages.cpp holds the shell; the pages migrated from the retired
    # Complete Showcase live one per file under src/controls/gallery/pages/.
    # All of them stay under the public-controls-only policy test below.
    set(gui_forms_gallery_page_sources
        src/controls/gallery/pages/snapshot-studio.cpp
        src/controls/gallery/pages/playback-desk.cpp
        src/controls/gallery/pages/print-workshop.cpp
        src/controls/gallery/pages/open-file.cpp
        src/controls/gallery/pages/mail-desk.cpp
        src/controls/gallery/pages/picture-properties.cpp
        src/controls/gallery/pages/editor-preferences.cpp
        src/controls/gallery/pages/control-spectrum.cpp
        src/controls/gallery/pages/controls-inspection.cpp
        src/controls/gallery/pages/ranges-and-progress.cpp
        src/controls/gallery/pages/containers-and-focus.cpp
        src/controls/gallery/pages/animation-laboratory.cpp
        src/controls/gallery/pages/states-and-diagnostics.cpp
        src/controls/gallery/pages/text-and-input.cpp
        src/controls/gallery/pages/collections-and-overlays.cpp
        src/controls/gallery/pages/values-and-spinners.cpp
        src/controls/gallery/pages/images-and-drawing.cpp
        src/controls/gallery/pages/tabs-and-pages.cpp
        src/controls/gallery/pages/checked-collections.cpp
        src/controls/gallery/pages/timing-and-tooltips.cpp
        src/controls/gallery/pages/dates-and-calendar.cpp
        src/controls/gallery/pages/dialogs-and-host-services.cpp
        src/controls/gallery/pages/retained-layout-panels.cpp
        src/controls/gallery/pages/css-layout-panels.cpp
        src/controls/gallery/pages/perceptual-depth.cpp
        src/controls/gallery/pages/dock-and-anchor.cpp
        src/controls/gallery/pages/docking-workspace.cpp
        src/controls/gallery/pages/docking-panels.cpp
        src/controls/gallery/pages/commands-and-menus.cpp
        src/controls/gallery/pages/tree-and-object-views.cpp
        src/controls/gallery/pages/choices-and-sections.cpp
        src/controls/gallery/pages/value-editors.cpp
        src/controls/gallery/pages/responsive-layouts.cpp
        src/controls/gallery/pages/anchored-overlays.cpp
        src/controls/gallery/pages/live-surfaces.cpp
        src/controls/gallery/pages/typography-and-inspection.cpp
        src/controls/gallery/pages/semantic-feedback.cpp
        src/controls/gallery/pages/notices-and-badges.cpp
        src/controls/gallery/pages/input-and-rules.cpp
        src/controls/gallery/pages/theme-settings.cpp
        src/controls/gallery/pages/spinners-and-rings.cpp
        src/controls/gallery/pages/instruments.cpp
        src/controls/gallery/pages/guided-tasks.cpp
        src/controls/gallery/pages/help-book.cpp
        src/controls/gallery/pages/industrial-surfaces.cpp
        src/controls/gallery/pages/node-graphs.cpp
        src/controls/gallery/pages/composite-controls.cpp
        src/controls/gallery/pages/lookups-and-pickers.cpp
        src/controls/gallery/pages/hit-areas.cpp
        src/controls/gallery/pages/media-and-motion.cpp
        src/controls/gallery/pages/graphics_exhibit.cpp
        src/controls/gallery/pages/graphics-polygons.cpp
        src/controls/gallery/pages/graphics-curves.cpp
        src/controls/gallery/pages/graphics-paths.cpp
        src/controls/gallery/pages/graphics-stress.cpp
        src/controls/gallery/pages/graphics-spheres.cpp
        src/controls/gallery/pages/graphics-mesh.cpp
        src/controls/gallery/pages/graphics-surface.cpp
        src/controls/gallery/pages/chart-marks.cpp
        src/controls/gallery/pages/navigation-patterns.cpp
        src/controls/gallery/pages/dashboard-pieces.cpp
        src/controls/gallery/pages/lcd-panes.cpp
        src/controls/gallery/pages/authoring-pieces.cpp
        src/controls/gallery/pages/workspaces-and-themes.cpp
        src/controls/gallery/pages/ui-templates.cpp
    )
    # The four bridge panels show an ARINC 661 half imported from definition
    # files (GUIForms::A661): without GUI_FORMS_BUILD_A661 they are left out
    # of the model and of its page lists (GUI_FORMS_GALLERY_BRIDGE_PANELS,
    # demo/gallery_page_specs.hpp and pages.hpp), and every other page is
    # built unchanged. (cmake/A661.cmake is included only outside a
    # high-integrity build, which has no Gallery model either.)
    if(GUI_FORMS_BUILD_A661 AND NOT GUI_FORMS_HIGH_INTEGRITY)
        set(gui_forms_gallery_bridge_panels 1)
        list(APPEND gui_forms_gallery_page_sources
            src/controls/gallery/pages/bridge_panels.cpp
            src/controls/gallery/pages/bridge_panels_a661.cpp
            src/controls/gallery/pages/avionics-panel.cpp
            src/controls/gallery/pages/naval-panel.cpp
            src/controls/gallery/pages/radio-panel.cpp
            src/controls/gallery/pages/engine-room-panel.cpp)
    else()
        set(gui_forms_gallery_bridge_panels 0)
    endif()
    add_library(gui_forms_gallery_model STATIC
        src/controls/gallery_controls.cpp
        src/controls/gallery_pages.cpp
        ${gui_forms_gallery_page_sources}
        demo/gallery.cpp
        demo/gallery_model.cpp
        demo/gallery_instrument.cpp
        demo/gallery_parts.cpp
    )
    # The page header's Source button (src/controls/gallery/page_sources.hpp):
    # the page builders, the shared page parts and the page documents,
    # embedded at build time by cmake/GalleryPageSources.cmake into an
    # include beside the generated forms; only gallery_pages.cpp reads it.
    file(GLOB gui_forms_gallery_embedded_sources CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/src/controls/gallery/pages/*.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/controls/gallery/pages/demo_parts.hpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/demo/pages/*.form"
        "${CMAKE_CURRENT_SOURCE_DIR}/demo/pages/templates/*.form"
        "${CMAKE_CURRENT_SOURCE_DIR}/demo/gallery_form_pages.form")
    set(gui_forms_gallery_page_sources_include "${CMAKE_CURRENT_BINARY_DIR}/gui_forms_forms/gallery_page_sources.inc")
    add_custom_command(OUTPUT "${gui_forms_gallery_page_sources_include}"
        COMMAND "${CMAKE_COMMAND}" "-DROOT=${CMAKE_CURRENT_SOURCE_DIR}"
                "-DOUTPUT=${gui_forms_gallery_page_sources_include}"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/GalleryPageSources.cmake"
        DEPENDS ${gui_forms_gallery_embedded_sources} "${CMAKE_CURRENT_SOURCE_DIR}/cmake/GalleryPageSources.cmake"
        COMMENT "Embedding the Gallery page sources for the Source button"
        VERBATIM)
    target_sources(gui_forms_gallery_model PRIVATE "${gui_forms_gallery_page_sources_include}")
    target_include_directories(gui_forms_gallery_model PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/demo>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src/controls>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}/gui_forms_gallery>
    )
    # The industrial-surfaces page's lamps read the bakes Core ships
    # (shipped_light_plane_store): no directory is named.
    target_compile_definitions(gui_forms_gallery_model PRIVATE
        GUI_FORMS_VERSION_STRING="${PROJECT_VERSION}")
    # Installed, the model names no GUI.Forms library: a program links it with
    # GUIForms::Application and a headless test with GUIForms::Controls, so a
    # process holds one engine (the SDK's linking rule).
    target_link_libraries(gui_forms_gallery_model PUBLIC $<BUILD_INTERFACE:gui_forms_controls>)
    # The timer page's easing calls STXlib's cosine (stxlib/math.hpp).
    target_link_libraries(gui_forms_gallery_model PRIVATE stxlib::algorithms)
    # The lab and demonstration controls its pages show (audit F9).
    # Installed, the model names GUIForms::Lab (GUI_FORMS_INSTALL_LAB) and
    # GUIForms::DemoControls (installed beside it).
    target_link_libraries(gui_forms_gallery_model PUBLIC gui_forms_lab gui_forms_demo_controls)
    # Whether the four bridge panels are in the model: public, so that every
    # reader of the page lists (the shell, the tests, an installed model's
    # programs) sees the same pages. The panels import their ARINC 661
    # halves through GUIForms::A661 (cmake/A661.cmake, included later: the
    # name is resolved at generation).
    target_compile_definitions(gui_forms_gallery_model PUBLIC
        GUI_FORMS_GALLERY_BRIDGE_PANELS=${gui_forms_gallery_bridge_panels})
    if(gui_forms_gallery_bridge_panels)
        target_link_libraries(gui_forms_gallery_model PRIVATE gui_forms_a661)
    endif()
    # The Gallery's window (stage B): demo/gallery.form, compiled into
    # gallery_window.hpp, the GalleryWindow class bound to its GalleryModel
    # (demo/gallery_model.hpp); gallery_context.hpp includes it, so its
    # directory is public.
    if(NOT GUI_FORMS_BUILD_FORM_COMPILER AND NOT GUI_FORMS_USE_HOST_TOOLS)
        message(FATAL_ERROR "The Gallery needs the form compiler: its window is "
                            "demo/gallery.form (set GUI_FORMS_BUILD_FORM_COMPILER=ON, or "
                            "GUI_FORMS_HOST_TOOLS_DIR for a host one)")
    endif()
    gui_forms_add_form(gui_forms_gallery_model demo/gallery.form
        CLASS GalleryWindow NAMESPACE gui_forms::gallery
        OUTPUT gui_forms_forms/gallery_window.hpp
        MODEL gui_forms::gallery::GalleryModel MODEL_HEADER gallery_model.hpp)
    # The Gallery's own pages, apart from the window so each control is
    # attached once (in its page body): a document class over the model.
    gui_forms_add_form(gui_forms_gallery_model demo/gallery_form_pages.form
        CLASS GalleryFormPagesDocument NAMESPACE gui_forms::gallery
        TYPES
            "gallery_lifecycle_card,gui_forms::gallery::LifecycleCard,user_control,gallery_parts.hpp"
            "gallery_collection,gui_forms::gallery::CollectionList,list_box,gallery_parts.hpp"
            "gallery_instrument,gui_forms::gallery::Instrument,user_control,gallery_instrument.hpp")
    # The pages converted to form documents (FD6.3), one class each.
    gui_forms_add_form(gui_forms_gallery_model demo/pages/typography-and-inspection.form
        CLASS TypographyDocument NAMESPACE gui_forms::gallery::pages COMPILER gui_forms_form_compiler_lab
        USED_BY src/controls/gallery/pages/typography-and-inspection.cpp)
    gui_forms_add_form(gui_forms_gallery_model demo/pages/animation-laboratory.form
        CLASS AnimationDocument NAMESPACE gui_forms::gallery::pages COMPILER gui_forms_form_compiler_lab
        USED_BY src/controls/gallery/pages/animation-laboratory.cpp)
    gui_forms_add_form(gui_forms_gallery_model demo/pages/collections-and-overlays.form
        CLASS CollectionsDocument NAMESPACE gui_forms::gallery::pages
        USED_BY src/controls/gallery/pages/collections-and-overlays.cpp)
    gui_forms_add_form(gui_forms_gallery_model demo/pages/images-and-drawing.form
        CLASS ImagesDocument NAMESPACE gui_forms::gallery::pages
        USED_BY src/controls/gallery/pages/images-and-drawing.cpp)
    gui_forms_add_form(gui_forms_gallery_model demo/pages/ranges-and-progress.form
        CLASS RangesDocument NAMESPACE gui_forms::gallery::pages
        USED_BY src/controls/gallery/pages/ranges-and-progress.cpp)
    gui_forms_add_form(gui_forms_gallery_model demo/pages/checked-collections.form
        CLASS CheckedCollectionsDocument NAMESPACE gui_forms::gallery::pages
        USED_BY src/controls/gallery/pages/checked-collections.cpp)
    gui_forms_add_form(gui_forms_gallery_model demo/pages/choices-and-sections.form
        CLASS ChoicesDocument NAMESPACE gui_forms::gallery::pages COMPILER gui_forms_form_compiler_lab
        USED_BY src/controls/gallery/pages/choices-and-sections.cpp)
    gui_forms_add_form(gui_forms_gallery_model demo/pages/tree-and-object-views.form
        CLASS TreeAndObjectViewsDocument NAMESPACE gui_forms::gallery::pages COMPILER gui_forms_form_compiler_lab
        USED_BY src/controls/gallery/pages/tree-and-object-views.cpp)
    gui_forms_add_form(gui_forms_gallery_model demo/pages/text-and-input.form
        CLASS TextAndInputDocument NAMESPACE gui_forms::gallery::pages
        USED_BY src/controls/gallery/pages/text-and-input.cpp)
    gui_forms_add_form(gui_forms_gallery_model demo/pages/states-and-diagnostics.form
        CLASS StatesDocument NAMESPACE gui_forms::gallery::pages
        USED_BY src/controls/gallery/pages/states-and-diagnostics.cpp)
    gui_forms_add_form(gui_forms_gallery_model demo/pages/timing-and-tooltips.form
        CLASS TimingDocument NAMESPACE gui_forms::gallery::pages
        USED_BY src/controls/gallery/pages/timing-and-tooltips.cpp)
    gui_forms_add_form(gui_forms_gallery_model demo/pages/dates-and-calendar.form
        CLASS DatesDocument NAMESPACE gui_forms::gallery::pages
        USED_BY src/controls/gallery/pages/dates-and-calendar.cpp)
    gui_forms_add_form(gui_forms_gallery_model demo/pages/values-and-spinners.form
        CLASS ValuesDocument NAMESPACE gui_forms::gallery::pages
        USED_BY src/controls/gallery/pages/values-and-spinners.cpp)
    gui_forms_add_form(gui_forms_gallery_model demo/pages/value-editors.form
        CLASS ValueEditorsDocument NAMESPACE gui_forms::gallery::pages COMPILER gui_forms_form_compiler_lab
        USED_BY src/controls/gallery/pages/value-editors.cpp)
    gui_forms_add_form(gui_forms_gallery_model demo/pages/dialogs-and-host-services.form
        CLASS HostServicesDocument NAMESPACE gui_forms::gallery::pages
        USED_BY src/controls/gallery/pages/dialogs-and-host-services.cpp)
    gui_forms_add_form(gui_forms_gallery_model demo/pages/semantic-feedback.form
        CLASS SemanticFeedbackDocument NAMESPACE gui_forms::gallery::pages
        USED_BY src/controls/gallery/pages/semantic-feedback.cpp)
    gui_forms_add_form(gui_forms_gallery_model demo/pages/notices-and-badges.form
        CLASS NoticesAndBadgesDocument NAMESPACE gui_forms::gallery::pages
        USED_BY src/controls/gallery/pages/notices-and-badges.cpp)
    gui_forms_add_form(gui_forms_gallery_model demo/pages/input-and-rules.form
        CLASS InputAndRulesDocument NAMESPACE gui_forms::gallery::pages
        USED_BY src/controls/gallery/pages/input-and-rules.cpp)
    # Original Gallery content and command images. The window loads
    # these through its public PNG registry, with no runtime file access.
    foreach(asset shore dawn dusk shore_small dawn_small dusk_small new compare export open print preview)
        set(snapshot_png "${CMAKE_CURRENT_SOURCE_DIR}/demo/assets/snapshots/${asset}.png")
        set(snapshot_inc "${CMAKE_CURRENT_BINARY_DIR}/gui_forms_forms/snapshot_${asset}.inc")
        add_custom_command(OUTPUT "${snapshot_inc}"
            COMMAND "${CMAKE_COMMAND}" "-DSOURCE=${snapshot_png}" "-DNAME=${asset}.png"
                    "-DOUTPUT=${snapshot_inc}" -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_text_file.cmake"
            DEPENDS "${snapshot_png}" "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_text_file.cmake"
            VERBATIM)
        target_sources(gui_forms_gallery_model PRIVATE "${snapshot_inc}")
    endforeach()
    gui_forms_add_form(gui_forms_gallery_model demo/pages/snapshot-studio.form
        CLASS SnapshotStudioDocument NAMESPACE gui_forms::gallery::pages
        USED_BY src/controls/gallery/pages/snapshot-studio.cpp)
    gui_forms_add_form(gui_forms_gallery_model demo/pages/playback-desk.form
        CLASS PlaybackDeskDocument NAMESPACE gui_forms::gallery::pages
        USED_BY src/controls/gallery/pages/playback-desk.cpp)
    gui_forms_add_form(gui_forms_gallery_model demo/pages/print-workshop.form
        CLASS PrintWorkshopDocument NAMESPACE gui_forms::gallery::pages
        USED_BY src/controls/gallery/pages/print-workshop.cpp)
    gui_forms_add_form(gui_forms_gallery_model demo/pages/open-file.form
        CLASS OpenFileDocument NAMESPACE gui_forms::gallery::pages
        USED_BY src/controls/gallery/pages/open-file.cpp)
    gui_forms_add_form(gui_forms_gallery_model demo/pages/mail-desk.form
        CLASS MailDeskDocument NAMESPACE gui_forms::gallery::pages
        USED_BY src/controls/gallery/pages/mail-desk.cpp)
    gui_forms_add_form(gui_forms_gallery_model demo/pages/picture-properties.form
        CLASS PicturePropertiesDocument NAMESPACE gui_forms::gallery::pages
        USED_BY src/controls/gallery/pages/picture-properties.cpp)
    gui_forms_add_form(gui_forms_gallery_model demo/pages/editor-preferences.form
        CLASS EditorPreferencesDocument NAMESPACE gui_forms::gallery::pages
        USED_BY src/controls/gallery/pages/editor-preferences.cpp)
    gui_forms_add_form(gui_forms_gallery_model demo/pages/theme-settings.form
        CLASS ThemeSettingsDocument NAMESPACE gui_forms::gallery::pages
        USED_BY src/controls/gallery/pages/theme-settings.cpp)
    gui_forms_add_form(gui_forms_gallery_model demo/pages/spinners-and-rings.form
        CLASS SpinnersAndRingsDocument NAMESPACE gui_forms::gallery::pages
        USED_BY src/controls/gallery/pages/spinners-and-rings.cpp)
    gui_forms_add_form(gui_forms_gallery_model demo/pages/instruments.form
        CLASS InstrumentsDocument NAMESPACE gui_forms::gallery::pages
        USED_BY src/controls/gallery/pages/instruments.cpp)
    gui_forms_add_form(gui_forms_gallery_model demo/pages/guided-tasks.form
        CLASS GuidedTasksDocument NAMESPACE gui_forms::gallery::pages
        USED_BY src/controls/gallery/pages/guided-tasks.cpp)
    gui_forms_add_form(gui_forms_gallery_model demo/pages/industrial-surfaces.form
        CLASS IndustrialSurfacesDocument NAMESPACE gui_forms::gallery::pages
        USED_BY src/controls/gallery/pages/industrial-surfaces.cpp)
    gui_forms_add_form(gui_forms_gallery_model demo/pages/node-graphs.form
        CLASS NodeGraphsDocument NAMESPACE gui_forms::gallery::pages
        USED_BY src/controls/gallery/pages/node-graphs.cpp)
    gui_forms_add_form(gui_forms_gallery_model demo/pages/help-book.form
        CLASS HelpBookPageDocument NAMESPACE gui_forms::gallery::pages
        USED_BY src/controls/gallery/pages/help-book.cpp)
    gui_forms_add_form(gui_forms_gallery_model demo/pages/control-spectrum.form
        CLASS ControlSpectrumDocument NAMESPACE gui_forms::gallery::pages
        USED_BY src/controls/gallery/pages/control-spectrum.cpp)
    gui_forms_add_form(gui_forms_gallery_model demo/pages/retained-layout-panels.form
        CLASS RetainedLayoutDocument NAMESPACE gui_forms::gallery::pages
        USED_BY src/controls/gallery/pages/retained-layout-panels.cpp)
    gui_forms_add_form(gui_forms_gallery_model demo/pages/responsive-layouts.form
        CLASS ResponsiveLayoutsDocument NAMESPACE gui_forms::gallery::pages
        USED_BY src/controls/gallery/pages/responsive-layouts.cpp)
    gui_forms_add_form(gui_forms_gallery_model demo/pages/css-layout-panels.form
        CLASS CssLayoutDocument NAMESPACE gui_forms::gallery::pages
        USED_BY src/controls/gallery/pages/css-layout-panels.cpp)
    gui_forms_add_form(gui_forms_gallery_model demo/pages/perceptual-depth.form
        CLASS PerceptualDepthDocument NAMESPACE gui_forms::gallery::pages
        USED_BY src/controls/gallery/pages/perceptual-depth.cpp)
    gui_forms_add_form(gui_forms_gallery_model demo/pages/dock-and-anchor.form
        CLASS DockAnchorDocument NAMESPACE gui_forms::gallery::pages
        USED_BY src/controls/gallery/pages/dock-and-anchor.cpp)
    gui_forms_add_form(gui_forms_gallery_model demo/pages/docking-workspace.form
        CLASS DockingWorkspaceDocument NAMESPACE gui_forms::gallery::pages
        USED_BY src/controls/gallery/pages/docking-workspace.cpp)
    gui_forms_add_form(gui_forms_gallery_model demo/pages/docking-panels.form
        CLASS DockingPanelsDocument NAMESPACE gui_forms::gallery::pages
        USED_BY src/controls/gallery/pages/docking-panels.cpp)
    gui_forms_add_form(gui_forms_gallery_model demo/pages/containers-and-focus.form
        CLASS ContainersDocument NAMESPACE gui_forms::gallery::pages
        USED_BY src/controls/gallery/pages/containers-and-focus.cpp)
    gui_forms_add_form(gui_forms_gallery_model demo/pages/tabs-and-pages.form
        CLASS TabsDocument NAMESPACE gui_forms::gallery::pages
        USED_BY src/controls/gallery/pages/tabs-and-pages.cpp)
    gui_forms_add_form(gui_forms_gallery_model demo/pages/anchored-overlays.form
        CLASS AnchoredOverlaysDocument NAMESPACE gui_forms::gallery::pages
        USED_BY src/controls/gallery/pages/anchored-overlays.cpp)
    gui_forms_add_form(gui_forms_gallery_model demo/pages/commands-and-menus.form
        CLASS CommandsDocument NAMESPACE gui_forms::gallery::pages
        USED_BY src/controls/gallery/pages/commands-and-menus.cpp)
    gui_forms_add_form(gui_forms_gallery_model demo/pages/live-surfaces.form
        CLASS LiveSurfacesDocument NAMESPACE gui_forms::gallery::pages
        USED_BY src/controls/gallery/pages/live-surfaces.cpp)
    # The composite-controls page (cp34): the worked examples generated as
    # classes, and a form naming them whose children fill the card's slot.
    # Each generated page header is included only by its page's source (the
    # composite classes through the composite-controls page's header), so
    # USED_BY keeps a changed document from rebuilding every gallery object.
    # The window and the form pages are included through gallery_context.hpp
    # by most sources, so they keep the default (every source).
    gui_forms_add_control(gui_forms_gallery_model demo/composites/toggle-pill.control
        CLASS TogglePill NAMESPACE gui_forms::gallery::composites
        USED_BY src/controls/gallery/pages/composite-controls.cpp)
    gui_forms_add_control(gui_forms_gallery_model demo/composites/card-with-action.control
        CLASS CardWithAction NAMESPACE gui_forms::gallery::composites
        USED_BY src/controls/gallery/pages/composite-controls.cpp)
    gui_forms_add_form(gui_forms_gallery_model demo/pages/composite-controls.form
        CLASS CompositeControlsDocument NAMESPACE gui_forms::gallery::pages
        USED_BY src/controls/gallery/pages/composite-controls.cpp
        COMPOSITES
            "demo/composites/toggle-pill.control,gui_forms::gallery::composites::TogglePill,toggle_pill_control.hpp"
            "demo/composites/card-with-action.control,gui_forms::gallery::composites::CardWithAction,card_with_action_control.hpp")
    if(gui_forms_gallery_bridge_panels)
        # The four bridge panels: the bridge composites (demo/bridge/controls),
        # OpenBridge-style controls made of stock controls, generated as classes
        # for the panel pages; the panel forms naming them; and the Lodestar
        # theme the pages set on each panel (its sheet only: the theme sets no
        # lengths, and its palette is its own).
        gui_forms_add_control(gui_forms_gallery_model demo/bridge/controls/bridge-alert-button.control
            CLASS BridgeAlertButton NAMESPACE gui_forms::gallery::bridge
            USED_BY src/controls/gallery/pages/avionics-panel.cpp src/controls/gallery/pages/naval-panel.cpp src/controls/gallery/pages/radio-panel.cpp src/controls/gallery/pages/engine-room-panel.cpp)
        gui_forms_add_control(gui_forms_gallery_model demo/bridge/controls/bridge-alert-row.control
            CLASS BridgeAlertRow NAMESPACE gui_forms::gallery::bridge
            USED_BY src/controls/gallery/pages/avionics-panel.cpp src/controls/gallery/pages/naval-panel.cpp src/controls/gallery/pages/radio-panel.cpp src/controls/gallery/pages/engine-room-panel.cpp)
        gui_forms_add_control(gui_forms_gallery_model demo/bridge/controls/bridge-attitude.control
            CLASS BridgeAttitude NAMESPACE gui_forms::gallery::bridge
            USED_BY src/controls/gallery/pages/avionics-panel.cpp src/controls/gallery/pages/naval-panel.cpp src/controls/gallery/pages/radio-panel.cpp src/controls/gallery/pages/engine-room-panel.cpp)
        gui_forms_add_control(gui_forms_gallery_model demo/bridge/controls/bridge-bar-gauge.control
            CLASS BridgeBarGauge NAMESPACE gui_forms::gallery::bridge
            USED_BY src/controls/gallery/pages/avionics-panel.cpp src/controls/gallery/pages/naval-panel.cpp src/controls/gallery/pages/radio-panel.cpp src/controls/gallery/pages/engine-room-panel.cpp)
        gui_forms_add_control(gui_forms_gallery_model demo/bridge/controls/bridge-brilliance.control
            CLASS BridgeBrilliance NAMESPACE gui_forms::gallery::bridge
            USED_BY src/controls/gallery/pages/avionics-panel.cpp src/controls/gallery/pages/naval-panel.cpp src/controls/gallery/pages/radio-panel.cpp src/controls/gallery/pages/engine-room-panel.cpp)
        gui_forms_add_control(gui_forms_gallery_model demo/bridge/controls/bridge-command-lever.control
            CLASS BridgeCommandLever NAMESPACE gui_forms::gallery::bridge
            USED_BY src/controls/gallery/pages/avionics-panel.cpp src/controls/gallery/pages/naval-panel.cpp src/controls/gallery/pages/radio-panel.cpp src/controls/gallery/pages/engine-room-panel.cpp)
        gui_forms_add_control(gui_forms_gallery_model demo/bridge/controls/bridge-frequency.control
            CLASS BridgeFrequency NAMESPACE gui_forms::gallery::bridge
            USED_BY src/controls/gallery/pages/avionics-panel.cpp src/controls/gallery/pages/naval-panel.cpp src/controls/gallery/pages/radio-panel.cpp src/controls/gallery/pages/engine-room-panel.cpp)
        gui_forms_add_control(gui_forms_gallery_model demo/bridge/controls/bridge-heading.control
            CLASS BridgeHeading NAMESPACE gui_forms::gallery::bridge
            USED_BY src/controls/gallery/pages/avionics-panel.cpp src/controls/gallery/pages/naval-panel.cpp src/controls/gallery/pages/radio-panel.cpp src/controls/gallery/pages/engine-room-panel.cpp)
        gui_forms_add_control(gui_forms_gallery_model demo/bridge/controls/bridge-mode-key.control
            CLASS BridgeModeKey NAMESPACE gui_forms::gallery::bridge
            USED_BY src/controls/gallery/pages/avionics-panel.cpp src/controls/gallery/pages/naval-panel.cpp src/controls/gallery/pages/radio-panel.cpp src/controls/gallery/pages/engine-room-panel.cpp)
        gui_forms_add_control(gui_forms_gallery_model demo/bridge/controls/bridge-radial-gauge.control
            CLASS BridgeRadialGauge NAMESPACE gui_forms::gallery::bridge
            USED_BY src/controls/gallery/pages/avionics-panel.cpp src/controls/gallery/pages/naval-panel.cpp src/controls/gallery/pages/radio-panel.cpp src/controls/gallery/pages/engine-room-panel.cpp)
        gui_forms_add_control(gui_forms_gallery_model demo/bridge/controls/bridge-rate-of-turn.control
            CLASS BridgeRateOfTurn NAMESPACE gui_forms::gallery::bridge
            USED_BY src/controls/gallery/pages/avionics-panel.cpp src/controls/gallery/pages/naval-panel.cpp src/controls/gallery/pages/radio-panel.cpp src/controls/gallery/pages/engine-room-panel.cpp)
        gui_forms_add_control(gui_forms_gallery_model demo/bridge/controls/bridge-readout.control
            CLASS BridgeReadout NAMESPACE gui_forms::gallery::bridge
            USED_BY src/controls/gallery/pages/avionics-panel.cpp src/controls/gallery/pages/naval-panel.cpp src/controls/gallery/pages/radio-panel.cpp src/controls/gallery/pages/engine-room-panel.cpp)
        gui_forms_add_control(gui_forms_gallery_model demo/bridge/controls/bridge-rudder.control
            CLASS BridgeRudder NAMESPACE gui_forms::gallery::bridge
            USED_BY src/controls/gallery/pages/avionics-panel.cpp src/controls/gallery/pages/naval-panel.cpp src/controls/gallery/pages/radio-panel.cpp src/controls/gallery/pages/engine-room-panel.cpp)
        gui_forms_add_control(gui_forms_gallery_model demo/bridge/controls/bridge-setpoint-readout.control
            CLASS BridgeSetpointReadout NAMESPACE gui_forms::gallery::bridge
            USED_BY src/controls/gallery/pages/avionics-panel.cpp src/controls/gallery/pages/naval-panel.cpp src/controls/gallery/pages/radio-panel.cpp src/controls/gallery/pages/engine-room-panel.cpp)
        gui_forms_add_control(gui_forms_gallery_model demo/bridge/controls/bridge-switch-unit.control
            CLASS BridgeSwitchUnit NAMESPACE gui_forms::gallery::bridge
            USED_BY src/controls/gallery/pages/avionics-panel.cpp src/controls/gallery/pages/naval-panel.cpp src/controls/gallery/pages/radio-panel.cpp src/controls/gallery/pages/engine-room-panel.cpp)
        gui_forms_add_control(gui_forms_gallery_model demo/bridge/controls/bridge-top-bar.control
            CLASS BridgeTopBar NAMESPACE gui_forms::gallery::bridge
            USED_BY src/controls/gallery/pages/avionics-panel.cpp src/controls/gallery/pages/naval-panel.cpp src/controls/gallery/pages/radio-panel.cpp src/controls/gallery/pages/engine-room-panel.cpp)
        gui_forms_add_form(gui_forms_gallery_model demo/pages/avionics-panel.form
            CLASS AvionicsPanelDocument NAMESPACE gui_forms::gallery::pages
            USED_BY src/controls/gallery/pages/avionics-panel.cpp
            COMPOSITES
                "demo/bridge/controls/bridge-alert-button.control,gui_forms::gallery::bridge::BridgeAlertButton,bridge_alert_button_control.hpp"
                "demo/bridge/controls/bridge-alert-row.control,gui_forms::gallery::bridge::BridgeAlertRow,bridge_alert_row_control.hpp"
                "demo/bridge/controls/bridge-attitude.control,gui_forms::gallery::bridge::BridgeAttitude,bridge_attitude_control.hpp"
                "demo/bridge/controls/bridge-bar-gauge.control,gui_forms::gallery::bridge::BridgeBarGauge,bridge_bar_gauge_control.hpp"
                "demo/bridge/controls/bridge-brilliance.control,gui_forms::gallery::bridge::BridgeBrilliance,bridge_brilliance_control.hpp"
                "demo/bridge/controls/bridge-command-lever.control,gui_forms::gallery::bridge::BridgeCommandLever,bridge_command_lever_control.hpp"
                "demo/bridge/controls/bridge-frequency.control,gui_forms::gallery::bridge::BridgeFrequency,bridge_frequency_control.hpp"
                "demo/bridge/controls/bridge-heading.control,gui_forms::gallery::bridge::BridgeHeading,bridge_heading_control.hpp"
                "demo/bridge/controls/bridge-mode-key.control,gui_forms::gallery::bridge::BridgeModeKey,bridge_mode_key_control.hpp"
                "demo/bridge/controls/bridge-radial-gauge.control,gui_forms::gallery::bridge::BridgeRadialGauge,bridge_radial_gauge_control.hpp"
                "demo/bridge/controls/bridge-rate-of-turn.control,gui_forms::gallery::bridge::BridgeRateOfTurn,bridge_rate_of_turn_control.hpp"
                "demo/bridge/controls/bridge-readout.control,gui_forms::gallery::bridge::BridgeReadout,bridge_readout_control.hpp"
                "demo/bridge/controls/bridge-rudder.control,gui_forms::gallery::bridge::BridgeRudder,bridge_rudder_control.hpp"
                "demo/bridge/controls/bridge-setpoint-readout.control,gui_forms::gallery::bridge::BridgeSetpointReadout,bridge_setpoint_readout_control.hpp"
                "demo/bridge/controls/bridge-switch-unit.control,gui_forms::gallery::bridge::BridgeSwitchUnit,bridge_switch_unit_control.hpp"
                "demo/bridge/controls/bridge-top-bar.control,gui_forms::gallery::bridge::BridgeTopBar,bridge_top_bar_control.hpp")
        gui_forms_add_form(gui_forms_gallery_model demo/pages/naval-panel.form
            CLASS NavalPanelDocument NAMESPACE gui_forms::gallery::pages
            USED_BY src/controls/gallery/pages/naval-panel.cpp
            COMPOSITES
                "demo/bridge/controls/bridge-alert-button.control,gui_forms::gallery::bridge::BridgeAlertButton,bridge_alert_button_control.hpp"
                "demo/bridge/controls/bridge-alert-row.control,gui_forms::gallery::bridge::BridgeAlertRow,bridge_alert_row_control.hpp"
                "demo/bridge/controls/bridge-attitude.control,gui_forms::gallery::bridge::BridgeAttitude,bridge_attitude_control.hpp"
                "demo/bridge/controls/bridge-bar-gauge.control,gui_forms::gallery::bridge::BridgeBarGauge,bridge_bar_gauge_control.hpp"
                "demo/bridge/controls/bridge-brilliance.control,gui_forms::gallery::bridge::BridgeBrilliance,bridge_brilliance_control.hpp"
                "demo/bridge/controls/bridge-command-lever.control,gui_forms::gallery::bridge::BridgeCommandLever,bridge_command_lever_control.hpp"
                "demo/bridge/controls/bridge-frequency.control,gui_forms::gallery::bridge::BridgeFrequency,bridge_frequency_control.hpp"
                "demo/bridge/controls/bridge-heading.control,gui_forms::gallery::bridge::BridgeHeading,bridge_heading_control.hpp"
                "demo/bridge/controls/bridge-mode-key.control,gui_forms::gallery::bridge::BridgeModeKey,bridge_mode_key_control.hpp"
                "demo/bridge/controls/bridge-radial-gauge.control,gui_forms::gallery::bridge::BridgeRadialGauge,bridge_radial_gauge_control.hpp"
                "demo/bridge/controls/bridge-rate-of-turn.control,gui_forms::gallery::bridge::BridgeRateOfTurn,bridge_rate_of_turn_control.hpp"
                "demo/bridge/controls/bridge-readout.control,gui_forms::gallery::bridge::BridgeReadout,bridge_readout_control.hpp"
                "demo/bridge/controls/bridge-rudder.control,gui_forms::gallery::bridge::BridgeRudder,bridge_rudder_control.hpp"
                "demo/bridge/controls/bridge-setpoint-readout.control,gui_forms::gallery::bridge::BridgeSetpointReadout,bridge_setpoint_readout_control.hpp"
                "demo/bridge/controls/bridge-switch-unit.control,gui_forms::gallery::bridge::BridgeSwitchUnit,bridge_switch_unit_control.hpp"
                "demo/bridge/controls/bridge-top-bar.control,gui_forms::gallery::bridge::BridgeTopBar,bridge_top_bar_control.hpp")
        gui_forms_add_form(gui_forms_gallery_model demo/pages/radio-panel.form
            CLASS RadioPanelDocument NAMESPACE gui_forms::gallery::pages
            USED_BY src/controls/gallery/pages/radio-panel.cpp
            COMPOSITES
                "demo/bridge/controls/bridge-alert-button.control,gui_forms::gallery::bridge::BridgeAlertButton,bridge_alert_button_control.hpp"
                "demo/bridge/controls/bridge-alert-row.control,gui_forms::gallery::bridge::BridgeAlertRow,bridge_alert_row_control.hpp"
                "demo/bridge/controls/bridge-attitude.control,gui_forms::gallery::bridge::BridgeAttitude,bridge_attitude_control.hpp"
                "demo/bridge/controls/bridge-bar-gauge.control,gui_forms::gallery::bridge::BridgeBarGauge,bridge_bar_gauge_control.hpp"
                "demo/bridge/controls/bridge-brilliance.control,gui_forms::gallery::bridge::BridgeBrilliance,bridge_brilliance_control.hpp"
                "demo/bridge/controls/bridge-command-lever.control,gui_forms::gallery::bridge::BridgeCommandLever,bridge_command_lever_control.hpp"
                "demo/bridge/controls/bridge-frequency.control,gui_forms::gallery::bridge::BridgeFrequency,bridge_frequency_control.hpp"
                "demo/bridge/controls/bridge-heading.control,gui_forms::gallery::bridge::BridgeHeading,bridge_heading_control.hpp"
                "demo/bridge/controls/bridge-mode-key.control,gui_forms::gallery::bridge::BridgeModeKey,bridge_mode_key_control.hpp"
                "demo/bridge/controls/bridge-radial-gauge.control,gui_forms::gallery::bridge::BridgeRadialGauge,bridge_radial_gauge_control.hpp"
                "demo/bridge/controls/bridge-rate-of-turn.control,gui_forms::gallery::bridge::BridgeRateOfTurn,bridge_rate_of_turn_control.hpp"
                "demo/bridge/controls/bridge-readout.control,gui_forms::gallery::bridge::BridgeReadout,bridge_readout_control.hpp"
                "demo/bridge/controls/bridge-rudder.control,gui_forms::gallery::bridge::BridgeRudder,bridge_rudder_control.hpp"
                "demo/bridge/controls/bridge-setpoint-readout.control,gui_forms::gallery::bridge::BridgeSetpointReadout,bridge_setpoint_readout_control.hpp"
                "demo/bridge/controls/bridge-switch-unit.control,gui_forms::gallery::bridge::BridgeSwitchUnit,bridge_switch_unit_control.hpp"
                "demo/bridge/controls/bridge-top-bar.control,gui_forms::gallery::bridge::BridgeTopBar,bridge_top_bar_control.hpp")
        gui_forms_add_form(gui_forms_gallery_model demo/pages/engine-room-panel.form
            CLASS EngineRoomPanelDocument NAMESPACE gui_forms::gallery::pages
            USED_BY src/controls/gallery/pages/engine-room-panel.cpp
            COMPOSITES
                "demo/bridge/controls/bridge-alert-button.control,gui_forms::gallery::bridge::BridgeAlertButton,bridge_alert_button_control.hpp"
                "demo/bridge/controls/bridge-alert-row.control,gui_forms::gallery::bridge::BridgeAlertRow,bridge_alert_row_control.hpp"
                "demo/bridge/controls/bridge-attitude.control,gui_forms::gallery::bridge::BridgeAttitude,bridge_attitude_control.hpp"
                "demo/bridge/controls/bridge-bar-gauge.control,gui_forms::gallery::bridge::BridgeBarGauge,bridge_bar_gauge_control.hpp"
                "demo/bridge/controls/bridge-brilliance.control,gui_forms::gallery::bridge::BridgeBrilliance,bridge_brilliance_control.hpp"
                "demo/bridge/controls/bridge-command-lever.control,gui_forms::gallery::bridge::BridgeCommandLever,bridge_command_lever_control.hpp"
                "demo/bridge/controls/bridge-frequency.control,gui_forms::gallery::bridge::BridgeFrequency,bridge_frequency_control.hpp"
                "demo/bridge/controls/bridge-heading.control,gui_forms::gallery::bridge::BridgeHeading,bridge_heading_control.hpp"
                "demo/bridge/controls/bridge-mode-key.control,gui_forms::gallery::bridge::BridgeModeKey,bridge_mode_key_control.hpp"
                "demo/bridge/controls/bridge-radial-gauge.control,gui_forms::gallery::bridge::BridgeRadialGauge,bridge_radial_gauge_control.hpp"
                "demo/bridge/controls/bridge-rate-of-turn.control,gui_forms::gallery::bridge::BridgeRateOfTurn,bridge_rate_of_turn_control.hpp"
                "demo/bridge/controls/bridge-readout.control,gui_forms::gallery::bridge::BridgeReadout,bridge_readout_control.hpp"
                "demo/bridge/controls/bridge-rudder.control,gui_forms::gallery::bridge::BridgeRudder,bridge_rudder_control.hpp"
                "demo/bridge/controls/bridge-setpoint-readout.control,gui_forms::gallery::bridge::BridgeSetpointReadout,bridge_setpoint_readout_control.hpp"
                "demo/bridge/controls/bridge-switch-unit.control,gui_forms::gallery::bridge::BridgeSwitchUnit,bridge_switch_unit_control.hpp"
                "demo/bridge/controls/bridge-top-bar.control,gui_forms::gallery::bridge::BridgeTopBar,bridge_top_bar_control.hpp")
        gui_forms_add_theme(gui_forms_gallery_model demo/themes/lodestar CHECK
            FUNCTION lodestar_theme_package NAMESPACE gui_forms::gallery
            FORMS demo/pages/avionics-panel.form demo/pages/naval-panel.form
                demo/pages/radio-panel.form demo/pages/engine-room-panel.form)
    endif()
    # The ui-templates page's four starting screens, one document class
    # each, placed on the page whole.
    gui_forms_add_form(gui_forms_gallery_model demo/pages/templates/template-sign-in.form
        CLASS TemplateSignInDocument NAMESPACE gui_forms::gallery::pages
        USED_BY src/controls/gallery/pages/ui-templates.cpp)
    gui_forms_add_form(gui_forms_gallery_model demo/pages/templates/template-settings.form
        CLASS TemplateSettingsDocument NAMESPACE gui_forms::gallery::pages
        USED_BY src/controls/gallery/pages/ui-templates.cpp)
    gui_forms_add_form(gui_forms_gallery_model demo/pages/templates/template-record.form
        CLASS TemplateRecordDocument NAMESPACE gui_forms::gallery::pages
        USED_BY src/controls/gallery/pages/ui-templates.cpp)
    gui_forms_add_form(gui_forms_gallery_model demo/pages/templates/template-dashboard.form
        CLASS TemplateDashboardDocument NAMESPACE gui_forms::gallery::pages
        USED_BY src/controls/gallery/pages/ui-templates.cpp)
    # The Gallery's project theme (owner rulings of 2026-11-04): the forms
    # name roles by class; the theme gives the roles their look.
    gui_forms_add_theme(gui_forms_gallery_model demo/themes/gallery CHECK
        FUNCTION gallery_theme_package NAMESPACE gui_forms::gallery
        FORMS demo/gallery.form demo/gallery_form_pages.form demo/pages/typography-and-inspection.form
            demo/pages/animation-laboratory.form demo/pages/collections-and-overlays.form
            demo/pages/images-and-drawing.form demo/pages/ranges-and-progress.form
            demo/pages/semantic-feedback.form demo/pages/control-spectrum.form
            demo/pages/notices-and-badges.form
            demo/pages/input-and-rules.form demo/pages/theme-settings.form
            demo/pages/snapshot-studio.form demo/pages/playback-desk.form demo/pages/print-workshop.form
            demo/pages/open-file.form demo/pages/mail-desk.form
            demo/pages/picture-properties.form demo/pages/editor-preferences.form
            demo/pages/spinners-and-rings.form
            demo/pages/instruments.form demo/pages/guided-tasks.form demo/pages/help-book.form
            demo/pages/retained-layout-panels.form demo/pages/responsive-layouts.form
            demo/pages/css-layout-panels.form demo/pages/perceptual-depth.form
            demo/pages/checked-collections.form demo/pages/choices-and-sections.form
            demo/pages/tree-and-object-views.form demo/pages/text-and-input.form
            demo/pages/states-and-diagnostics.form demo/pages/timing-and-tooltips.form
            demo/pages/dates-and-calendar.form demo/pages/values-and-spinners.form
            demo/pages/value-editors.form demo/pages/dialogs-and-host-services.form
            demo/pages/dock-and-anchor.form demo/pages/docking-workspace.form demo/pages/docking-panels.form
            demo/pages/containers-and-focus.form demo/pages/tabs-and-pages.form
            demo/pages/anchored-overlays.form demo/pages/commands-and-menus.form
            demo/pages/live-surfaces.form demo/pages/industrial-surfaces.form
            demo/pages/node-graphs.form)
    # The industrial-surfaces page's theme and the GOST palette it imports
    # (skeudoindustrial surfaces, phases 4 and 5). The industrial package is
    # checked with the palette installed in the check's library, as the
    # page installs it (theme_check --library); the palette is checked
    # through that import.
    gui_forms_add_theme(gui_forms_gallery_model demo/themes/gost_paints
        FUNCTION gost_paints_theme_package NAMESPACE gui_forms::gallery)
    gui_forms_add_theme(gui_forms_gallery_model demo/themes/industrial CHECK
        LIBRARY demo/themes/gost_paints
        FUNCTION industrial_theme_package NAMESPACE gui_forms::gallery)
    target_include_directories(gui_forms_gallery_model PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/gui_forms_forms>)
    # The Gallery is compiled with the localizable-literal plugin: its own
    # literals are the first table a translator reads.
    gui_forms_compile_with_localizable_plugin(gui_forms_gallery_model)
    # GUIForms::GalleryModel, for malkuth-software/gui_forms_devkit, which
    # builds the Gallery executables against an installed SDK: the static model and its one
    # entry header, gui_forms_gallery/gallery.hpp.
    if(GUI_FORMS_INSTALL_GALLERY_MODEL)
        set_target_properties(gui_forms_gallery_model PROPERTIES EXPORT_NAME GalleryModel)
        # Components gallery_model, demo_controls and lab (above): a full
        # install (every native job's SDK, tools/toolkit_configure.py) carries
        # all three, which gui_forms_devkit's programs link as GUIForms::GalleryModel,
        # GUIForms::DemoControls and GUIForms::Lab.
        install(TARGETS gui_forms_gallery_model
                EXPORT GUIFormsGalleryModelTargets
                ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR} COMPONENT gallery_model)
        install(FILES demo/gallery.hpp DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/gui_forms_gallery
                COMPONENT gallery_model)
        # The demonstration controls the pages show (audit F9), in their
        # own component; the lab controls come from GUIForms::Lab.
        install(TARGETS gui_forms_demo_controls
                EXPORT GUIFormsGalleryModelTargets
                ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR} COMPONENT demo_controls)
        install(DIRECTORY demo/lab_controls/include/gui_forms_demo
                DESTINATION ${CMAKE_INSTALL_INCLUDEDIR} COMPONENT demo_controls)
        # The Gallery's form compiler (GUIForms::form_compiler_lab), which
        # knows the lab and demonstration controls the pages name: an SDK
        # consumer that generates the page documents passes it as
        # gui_forms_add_form's COMPILER (examples/reference).
        # A cross build without GUI_FORMS_BUILD_FORM_COMPILER generates
        # with the host's and has none of its own to install.
        if(TARGET gui_forms_form_compiler_lab)
            set_target_properties(gui_forms_form_compiler_lab PROPERTIES EXPORT_NAME form_compiler_lab)
            install(TARGETS gui_forms_form_compiler_lab
                    EXPORT GUIFormsGalleryModelTargets
                    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT demo_controls)
        endif()
        install(EXPORT GUIFormsGalleryModelTargets
                FILE GUIFormsGalleryModelTargets.cmake
                NAMESPACE GUIForms::
                DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/GUIForms
                COMPONENT gallery_model)
    endif()
endif()
# Three lab models the tests read with GUI.Forms' private sources
# (gui_forms_tests' compositor, custom-chrome and layered-material suites
# read the Skia raster and the headless host), so they stay with the
# library and the test cache builds them (coordinator, 2026-11-25). The lab
# programs are gui_forms_devkit's; these are never installed.
# demo/labs/program_options.hpp and visual_inspector_poll.hpp are the two
# shell headers the models include.
if(TARGET gui_forms_gallery_model)
    add_library(gui_forms_compositor_lab_model STATIC demo/labs/compositor_lab.cpp)
    target_include_directories(gui_forms_compositor_lab_model PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/demo/labs)
    target_link_libraries(gui_forms_compositor_lab_model PUBLIC gui_forms_controls)
    add_library(gui_forms_layered_material_lab_model STATIC demo/labs/layered_material_lab.cpp)
    target_include_directories(gui_forms_layered_material_lab_model PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/demo/labs)
    target_link_libraries(gui_forms_layered_material_lab_model PUBLIC gui_forms_controls gui_forms_demo_controls)
    add_library(gui_forms_custom_chrome_lab_model STATIC demo/labs/custom_chrome_lab.cpp)
    target_include_directories(gui_forms_custom_chrome_lab_model PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/demo/labs)
    target_link_libraries(gui_forms_custom_chrome_lab_model PUBLIC gui_forms_controls gui_forms_demo_controls)
endif()

# The internal-allocation gate's runtime leg (tools/internal_allocation_trace;
# owner, 2026-12-15: "anything internal is on our allocator"): the Gallery,
# headless, in a program that links GUI.Forms statically without the
# library-allocator opt-in, recording each call of its own operator new.
# tools/internal_allocations/trace_report.py judges the records. It links no
# desktop host, so the opt-in loop below leaves it alone. Not on Windows
# (the POSIX trace and symbolizer route) nor the browser target.
if(TARGET gui_forms_gallery_model AND NOT EMSCRIPTEN AND NOT WIN32)
    add_executable(gui_forms_internal_allocation_trace tools/internal_allocation_trace/internal_allocation_trace.cpp)
    target_link_libraries(gui_forms_internal_allocation_trace PRIVATE gui_forms_gallery_model gui_forms_host_headless
                                                                      stxlib::boundary)
    if(NOT APPLE)
        target_link_libraries(gui_forms_internal_allocation_trace PRIVATE ${CMAKE_DL_LIBS})
    endif()
endif()

# The internal-allocation gate's static leg (tools/check_internal_allocations.py):
# a call graph over the first-party archives' bitcode, so it needs a tree
# whose archives are ThinLTO bitcode (GUI_FORMS_LTO=ON, Release). `cmake
# --build <tree> --target gui_forms_check_internal_allocations` runs it in
# report mode until tools/internal_allocations/baseline.toml is gone.
set(GUI_FORMS_INTERNAL_ALLOCATION_ARCHIVES
    gui_forms_memory gui_forms_core gui_forms_controls gui_forms_module gui_forms_text_engine gui_forms_audio
    gui_forms_a661 gui_forms_plot_primitives gui_forms_threading gui_forms_host_headless gui_forms_theme_bakes_all
    gui_drawing_core gui_drawing_c_api)
set(_gf_internal_allocation_files)
set(_gf_internal_allocation_targets)
foreach(_gf_archive IN LISTS GUI_FORMS_INTERNAL_ALLOCATION_ARCHIVES)
    if(TARGET ${_gf_archive})
        list(APPEND _gf_internal_allocation_files "$<TARGET_FILE:${_gf_archive}>")
        list(APPEND _gf_internal_allocation_targets ${_gf_archive})
    endif()
endforeach()
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    add_custom_target(gui_forms_check_internal_allocations
        COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_internal_allocations.py"
                --root "${CMAKE_CURRENT_SOURCE_DIR}" --cache "${CMAKE_CURRENT_BINARY_DIR}/internal_allocations"
                --llvm-bin "$<PATH:GET_PARENT_PATH,${CMAKE_CXX_COMPILER}>"
                --json "${CMAKE_CURRENT_BINARY_DIR}/internal_allocations/report.json"
                ${_gf_internal_allocation_files}
        DEPENDS ${_gf_internal_allocation_targets}
        COMMENT "Internal allocations off STXlib's allocator (tools/check_internal_allocations.py)"
        VERBATIM)
endif()

if(GUI_FORMS_INSTALL_GALLERY_MODEL AND NOT TARGET gui_forms_gallery_model)
    message(FATAL_ERROR "GUI_FORMS_INSTALL_GALLERY_MODEL needs GUI_FORMS_BUILD_GALLERY_MODEL")
endif()
# The installed Gallery model's pages show CorrespondenceView, ReviewCard and
# InstrumentRack, which only the lab library installs (audit F9): no page is
# dropped to make the install work.
if(GUI_FORMS_INSTALL_GALLERY_MODEL AND NOT GUI_FORMS_INSTALL_LAB)
    message(FATAL_ERROR "GUI_FORMS_INSTALL_GALLERY_MODEL needs GUI_FORMS_INSTALL_LAB=ON: the installed "
                        "Gallery model links the lab controls (GUIForms::Lab) its pages show")
endif()

# D2: the documentation's control previews, one PNG per stock specimen in the
# windows-professional theme (tools/preview_capture/preview_capture.cpp), run
# by tools/capture_previews.py. Built with the Gallery model so CI compiles
# it on every host; never installed.
if(TARGET gui_forms_application AND GUI_FORMS_BUILD_GALLERY_MODEL)
    add_executable(gui_forms_preview_capture tools/preview_capture/preview_capture.cpp)
    target_link_libraries(gui_forms_preview_capture PRIVATE gui_forms_application)
endif()

# The framebuffer panel (examples/framebuffer_panel): the framebuffer host's
# first-run check on a board (channel order, touch, keyboard). Built with the
# host; never installed.
# On Haiku the same program is the Haiku host's proof: one window on the
# desktop that paints, takes the mouse and keyboard, and closes.
if((GUI_FORMS_ENABLE_FRAMEBUFFER_HOST OR CMAKE_SYSTEM_NAME STREQUAL "Haiku") AND TARGET gui_forms_application)
    add_executable(gui_forms_framebuffer_panel examples/framebuffer_panel/main.cpp)
    target_link_libraries(gui_forms_framebuffer_panel PRIVATE gui_forms_application)
endif()

# gui_forms_tests' menu probe: the Gallery model under Application::run, so
# menus open in Popup windows (gui_forms_tests tools/menu_probe.py and
# popup_margin_probe.py drive it). Application::run is built in (not the
# shared application library), since the Gallery model links the static
# controls. A test fixture, not one of the programs (gui_forms_devkit has
# those); never installed.
if(TARGET gui_forms_gallery_model AND GUI_FORMS_ENABLE_WINDOWS_HOST)
    add_executable(gui_forms_menu_probe_windows
        src/host/windows/menu_probe_main.cpp
        src/runtime/application/application.cpp
    )
    target_compile_definitions(gui_forms_menu_probe_windows PRIVATE
        GUI_FORMS_APPLICATION_WINDOWS=1 GUI_FORMS_APPLICATION_SKIA=1)
    target_link_libraries(gui_forms_menu_probe_windows PRIVATE
        gui_forms_gallery_model
        gui_forms_host_windows
    )
endif()


# Installed consumers need the notices for the code incorporated in the library.
if(GUI_FORMS_BUILD_AUDIO)
    include(cmake/Audio.cmake)
endif()
if(GUI_FORMS_BUILD_A661 AND NOT GUI_FORMS_HIGH_INTEGRITY)
    include(cmake/A661.cmake)
endif()

# No installed GUI.Forms program or library needs a run-time search path for
# another: every first-party library is a static archive linked into its
# module (one module, 2026-11-15), and the C ABI library holds the engine
# itself.

if(TARGET gui_forms_application)
    target_link_libraries(gui_forms_application PUBLIC GUIForms::Threading GUIForms::Memory)
    # STXlib's state (cmake/Stx.cmake): a static archive since the one-module
    # decision, so the program holds the one allocator, identity issuer and
    # SIMD selection, which the engine's copy of STXlib's static code (the
    # row height index, src/runtime/stxlib_state_probe.cpp) and the program's
    # own STXlib code both reach.
    target_link_libraries(gui_forms_application PUBLIC stxlib::boundary stxlib::state)
endif()
# The opt-in whole-program allocator (include/gui_forms/allocation/
# library_memory/library_memory.hpp; owner, 2026-11-22): a program GUI.Forms'
# projects issue may put all its C++ allocations on STXlib's allocator by
# compiling src/runtime/program_allocator/program_allocator_replacement.cpp
# into itself. Never a default, and only for an executable: a shared library
# or plugin would replace operator new for the process that loads it. The
# installed package defines the same function (cmake/GUIFormsConfig.cmake.in)
# over the installed copy of the source. The replacement uses the teardown
# reserve of GUIForms::Memory, which the function links. The function names
# the source from its own file's directory, not from this directory's
# variables: a consumer that adds GUI.Forms with add_subdirectory calls it
# from a directory where they are not set (tools/subdirectory_consumer).
set(GUI_FORMS_PROGRAM_ALLOCATOR_SOURCE
    "${CMAKE_CURRENT_SOURCE_DIR}/src/runtime/program_allocator/program_allocator_replacement.cpp")
function(gui_forms_use_library_allocator target)
    get_target_property(_gf_type ${target} TYPE)
    if(NOT _gf_type STREQUAL "EXECUTABLE")
        message(FATAL_ERROR "gui_forms_use_library_allocator: ${target} is a ${_gf_type}; only a program may "
                            "replace operator new")
    endif()
    target_sources(${target} PRIVATE
                   "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/src/runtime/program_allocator/program_allocator_replacement.cpp")
    target_link_libraries(${target} PRIVATE GUIForms::Memory stxlib::boundary stxlib::state)
endfunction()
if(TARGET gui_forms_framebuffer_panel)
    gui_forms_use_library_allocator(gui_forms_framebuffer_panel)
endif()
install(FILES "${GUI_FORMS_PROGRAM_ALLOCATOR_SOURCE}" DESTINATION ${CMAKE_INSTALL_DATADIR}/GUIForms/program_allocator)
# The reference custom control (examples/link_page, docs/user/custom-controls.md), as source: the
# devkit's example app and app template build their interaction tests from these files
# (GUIForms_REFERENCE_DIR) instead of keeping copies of them (STXC J6).
install(FILES examples/link_page/link_page.hpp examples/link_page/link_page.cpp
              examples/link_page/sample_document.hpp examples/link_page/sample_document.cpp
              examples/link_page/README.md
        DESTINATION ${CMAKE_INSTALL_DATADIR}/GUIForms/reference/link_page)
# The proof that the opt-in binds (tools/allocator_probe/allocator_probe.cpp):
# one program that opts in and one that does not, which tools/ci_build.py
# runs on every desktop host.
if(NOT EMSCRIPTEN)
    foreach(_gf_probe IN ITEMS gui_forms_allocator_probe gui_forms_allocator_probe_control)
        add_executable(${_gf_probe} tools/allocator_probe/allocator_probe.cpp)
        target_link_libraries(${_gf_probe} PRIVATE GUIForms::Memory stxlib::boundary stxlib::state)
    endforeach()
    target_compile_definitions(gui_forms_allocator_probe PRIVATE GUI_FORMS_PROBE_OPTED_IN=1)
    target_compile_definitions(gui_forms_allocator_probe_control PRIVATE GUI_FORMS_PROBE_OPTED_IN=0)
    gui_forms_use_library_allocator(gui_forms_allocator_probe)
endif()
# The post-start-up measurement's probe (tools/allocation_sites_probe):
# only in the measurement build (GUI_FORMS_ALLOCATION_SITES).
if(GUI_FORMS_ALLOCATION_SITES AND NOT EMSCRIPTEN)
    add_executable(gui_forms_allocation_sites_probe tools/allocation_sites_probe/allocation_sites_probe.cpp)
    target_link_libraries(gui_forms_allocation_sites_probe PRIVATE GUIForms::Memory stxlib::boundary stxlib::state)
endif()

# The text masks join the Application library's archives
# (GUI_FORMS_APPLICATION_ARCHIVES) before the package reads them, so the
# installed libgui_forms_application.a holds them.
include(cmake/ApplicationText.cmake)
include(cmake/ApplicationPackage.cmake)

include(cmake/CAbi.cmake)

install(FILES cmake/llvm.cmake cmake/llvm-check-linker.cmake DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/GUIForms)
# The installed toolchain file links macOS consumers with the patched
# ld64.lld template_harness pins (cmake/llvm.cmake): the SDK carries the
# harness's pinned_lld.py and toolchain.lock beside it, since a consumer has
# no harness checkout. Taken from the harness this build used.
if(APPLE)
    cmake_path(GET CMAKE_CURRENT_SOURCE_DIR PARENT_PATH _gf_install_workspace)
    set(_gf_install_harness "${_gf_install_workspace}/template_harness/harness")
    if(NOT EXISTS "${_gf_install_harness}/pinned_lld.py" OR NOT EXISTS "${_gf_install_harness}/toolchain.lock")
        message(FATAL_ERROR "The macOS SDK carries template_harness's pinned_lld.py and toolchain.lock, and "
                            "${_gf_install_harness} lacks them (template_harness 649870b9 or later)")
    endif()
    install(FILES "${_gf_install_harness}/pinned_lld.py" "${_gf_install_harness}/toolchain.lock"
            DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/GUIForms/pinned_lld)
    # And the harness's macOS SDK rule (the macOS 15 SDK), which the installed
    # llvm.cmake includes from harness/.
    if(NOT EXISTS "${_gf_install_harness}/cmake/llvm-macos-sdk.cmake")
        message(FATAL_ERROR "The macOS SDK carries template_harness's cmake/llvm-macos-sdk.cmake, and "
                            "${_gf_install_harness} lacks it (template_harness claude/macos-sdk-15 or later)")
    endif()
    install(FILES "${_gf_install_harness}/cmake/llvm-macos-sdk.cmake"
            DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/GUIForms/harness)
endif()
# The SDK carries the stx prefix it was built with whole (libraries, headers,
# package configs, and the licences and provenance under share/licenses/<package>),
# so GUIFormsConfig's find_dependency calls find the packages beside GUI.Forms.
# The licences are also copied beside GUI.Forms' others. The package's tools
# (stx_fontpack_tool, stx_svg_pack) keep their execute bits (USE_SOURCE_PERMISSIONS).
install(DIRECTORY "${GUI_FORMS_STX_PREFIX_DIR}/" DESTINATION . USE_SOURCE_PERMISSIONS
        PATTERN gui-forms-stx.stamp EXCLUDE)
set(gui_forms_stx_licenses "${GUI_FORMS_STX_PREFIX_DIR}/share/licenses")
install(FILES ${gui_forms_stx_licenses}/stx_zlib/LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/GUIForms RENAME stx_zlib-LICENSE.txt)
install(FILES ${gui_forms_stx_licenses}/stx_zlib/LICENSE-puff.txt DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/GUIForms RENAME stx_zlib-LICENSE-puff.txt)
install(FILES ${gui_forms_stx_licenses}/stx_zlib/LICENSE-zlib.txt DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/GUIForms RENAME stx_zlib-LICENSE-zlib.txt)
install(FILES ${gui_forms_stx_licenses}/stx_zlib/PROVENANCE.md DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/GUIForms RENAME stx_zlib-PROVENANCE.md)
install(FILES ${gui_forms_stx_licenses}/stx_png/LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/GUIForms RENAME stx_png-LICENSE.txt)
install(FILES ${gui_forms_stx_licenses}/stx_rtf2md/LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/GUIForms RENAME stx_rtf2md-LICENSE.txt)
install(FILES ${gui_forms_stx_licenses}/stx_rtf2md/PROVENANCE.md DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/GUIForms RENAME stx_rtf2md-PROVENANCE.md)
install(FILES ${gui_forms_stx_licenses}/stx_fontpack/LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/GUIForms RENAME stx_fontpack-LICENSE.txt)
install(FILES ${gui_forms_stx_licenses}/stx_fontpack/PROVENANCE.md DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/GUIForms RENAME stx_fontpack-PROVENANCE.md)
install(FILES ${gui_forms_stx_licenses}/stx_svg/LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/GUIForms RENAME stx_svg-LICENSE.txt)
install(FILES ${gui_forms_stx_licenses}/stx_svg/PROVENANCE.md DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/GUIForms RENAME stx_svg-PROVENANCE.md)
install(FILES ${gui_forms_stx_licenses}/stx_json/LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/GUIForms RENAME stx_json-LICENSE.txt)
install(FILES ${gui_forms_stx_licenses}/stx_json/PROVENANCE.md DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/GUIForms RENAME stx_json-PROVENANCE.md)
install(FILES ${gui_forms_stx_licenses}/stx_png/PROVENANCE.md DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/GUIForms RENAME stx_png-PROVENANCE.md)
install(FILES ${gui_forms_stx_licenses}/stx_raster3d/LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/GUIForms RENAME stx_raster3d-LICENSE.txt)
install(FILES ${gui_forms_stx_licenses}/stx_raster3d/PROVENANCE.md DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/GUIForms RENAME stx_raster3d-PROVENANCE.md)
# STXlib's licences, as stx installs them beside its packages (cmake/Stxlib.cmake
# there): STXlib, stx_btree (the row height index's sequence tree),
# stx_minmallocpp (STXlib's allocator, STXlib's own code; its NOTICE carries
# mimalloc's MIT notice, which it derives from), tzdata (its zone data) and
# the Unicode License v3 of its case-folding tables (CaseFolding.txt). That
# one is installed as stxlib-unicode-LICENSE.txt: Unicode-LICENSE.txt, the
# grapheme tables' licence below, differs from unicode-LICENSE.txt only in
# case, and the two would overwrite each other on macOS and Windows.
install(FILES ${gui_forms_stx_licenses}/stxlib/LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/GUIForms RENAME stxlib-LICENSE.txt)
install(FILES ${gui_forms_stx_licenses}/stxlib/stx_btree-LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/GUIForms RENAME stx_btree-LICENSE.txt)
install(FILES ${gui_forms_stx_licenses}/stxlib/stx_btree-NOTICE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/GUIForms RENAME stx_btree-NOTICE.txt)
install(FILES ${gui_forms_stx_licenses}/stxlib/stx_minmallocpp-NOTICE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/GUIForms RENAME stx_minmallocpp-NOTICE.txt)
install(FILES ${gui_forms_stx_licenses}/stxlib/tzdata-LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/GUIForms RENAME tzdata-LICENSE.txt)
install(FILES ${gui_forms_stx_licenses}/stxlib/unicode-LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/GUIForms RENAME stxlib-unicode-LICENSE.txt)
# STXlib 23a0025 (layout 13): the glyph face the text rasterizers draw with
# (stxlib::glyphs; its NOTICE carries the notices of ttf-parser, Skrifa and
# read-fonts and the FreeType Project's design it converts), and
# stxlib::markdown (MD4C's licence in its NOTICE, and the HTML Standard's
# named character references), both compiled into stxlib_algorithms.
install(FILES ${gui_forms_stx_licenses}/stxlib/glyphs-NOTICE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/GUIForms RENAME stxlib-glyphs-NOTICE.txt)
install(FILES ${gui_forms_stx_licenses}/stxlib/markdown-NOTICE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/GUIForms RENAME stxlib-markdown-NOTICE.txt)
install(FILES ${gui_forms_stx_licenses}/stxlib/whatwg-entities-LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/GUIForms RENAME whatwg-entities-LICENSE.txt)
# The stock icons are Heroicons vectors converted into the library at build
# time (assets/icons/heroicons/PROVENANCE.md); their MIT licence ships with it.
install(FILES assets/icons/heroicons/LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/GUIForms RENAME Heroicons-LICENSE.txt)
install(FILES assets/icons/heroicons/PROVENANCE.md DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/GUIForms RENAME Heroicons-PROVENANCE.md)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/GUIForms)
# Every third-party component the SDK and the programs ship, with its licence
# (THIRD_PARTY_NOTICES.md).
install(FILES THIRD_PARTY_NOTICES.md DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/GUIForms)
# The stx package keeps the stx source's licence files at their source paths.
set(gui_forms_stx_notices "${GUI_FORMS_STX_BUILD_PREFIX_DIR}/share/stx_text/notices")
install(FILES "${gui_forms_stx_notices}/third_party/unicode/LICENSE.txt" DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/GUIForms RENAME Unicode-LICENSE.txt)
if(GUI_FORMS_ENABLE_SKIA)
    install(FILES "${gui_forms_stx_notices}/stx_skia/LICENSE-Skia" DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/GUIForms RENAME Skia-LICENSE.txt)
    install(FILES "${gui_forms_stx_notices}/stx_skia/LICENSE" DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/GUIForms RENAME stx_skia-LICENSE.txt)
endif()


# Windows: the own-runtime MSVC target, the one GUI.Forms ships, embeds
# libc++, whose licence tools/own_runtime.py copies into
# GUI_FORMS_LIBCXX_PREFIX, and STXlib's runtime, whose notices the stx
# package installs (THIRD_PARTY_NOTICES.md). A MinGW-w64 build, which is not
# packaged, embeds the LLVM runtimes, winpthreads and the MinGW-w64 CRT
# (add_link_options(-static) above); their licences come from the toolchain
# prefix, the directory above the compiler's bin (the MinGW-w64 tree). The LLVM
# exception does not require them for embedded runtime code, and they are
# installed anyway.
if(GUI_FORMS_MSVC_RUNTIME STREQUAL "OWN" AND EXISTS "${GUI_FORMS_LIBCXX_PREFIX}/LICENSE.TXT")
    install(FILES "${GUI_FORMS_LIBCXX_PREFIX}/LICENSE.TXT" DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/GUIForms
            RENAME libc++-LICENSE.txt)
elseif(GUI_FORMS_MSVC_RUNTIME STREQUAL "OWN")
    message(WARNING "No libc++ licence at ${GUI_FORMS_LIBCXX_PREFIX}/LICENSE.TXT; the installed SDK will lack libc++-LICENSE.txt")
endif()
if(MINGW)
    get_filename_component(_gf_toolchain_bin "${CMAKE_CXX_COMPILER}" DIRECTORY)
    get_filename_component(_gf_toolchain_prefix "${_gf_toolchain_bin}" DIRECTORY)
    set(_gf_runtime_licence_sources
        libc++/LICENSE libunwind/LICENSE compiler-rt/LICENSE winpthreads/COPYING
        crt/COPYING.MinGW-w64-runtime.txt)
    set(_gf_runtime_licence_names
        libc++-LICENSE.txt libunwind-LICENSE.txt compiler-rt-LICENSE.txt winpthreads-COPYING.txt
        mingw-w64-runtime-COPYING.txt)
    foreach(_gf_source _gf_name IN ZIP_LISTS _gf_runtime_licence_sources _gf_runtime_licence_names)
        set(_gf_licence "${_gf_toolchain_prefix}/share/licenses/${_gf_source}")
        if(EXISTS "${_gf_licence}")
            install(FILES "${_gf_licence}" DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/GUIForms RENAME ${_gf_name})
        else()
            message(WARNING "Runtime licence ${_gf_licence} not found; the installed SDK will lack ${_gf_name}")
        endif()
    endforeach()
endif()
# Linux and FreeBSD: the installed shared libraries embed libc++, libc++abi and LLVM's
# libunwind (cmake/llvm.cmake links their archives), so the SDK carries
# their notices, the checked-in LLVM 23.1.7 files (packaging/licenses/llvm).
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" OR CMAKE_SYSTEM_NAME STREQUAL "FreeBSD")
    install(FILES packaging/licenses/llvm/libcxx-LICENSE.TXT DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/GUIForms RENAME libcxx-LICENSE.txt)
    install(FILES packaging/licenses/llvm/libcxxabi-LICENSE.TXT DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/GUIForms RENAME libcxxabi-LICENSE.txt)
    install(FILES packaging/licenses/llvm/libunwind-LICENSE.TXT DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/GUIForms RENAME libunwind-LICENSE.txt)
endif()


# The targets that compile the red/blue swap loops' replacements link stx_skia::swizzle: the
# core (material images), the controls (the raster canvas), the Windows drawing C API (its
# objects, which the C ABI library holds) and the Windows host (the test programs that
# compile windows_host.cpp link it in gui_forms_tests).
foreach(gui_forms_swizzle_target IN ITEMS gui_forms_core gui_forms_controls
        gui_drawing_c_api_objects gui_drawing_c_api gui_forms_host_windows)
    if(TARGET ${gui_forms_swizzle_target})
        target_link_libraries(${gui_forms_swizzle_target} PRIVATE stx_skia::swizzle)
    endif()
endforeach()
# The shared composite (src/core/text/composite) draws through stx_skia's blitters, which link no
# Skia code, so every build links them, with or without the Skia renderer.
target_link_libraries(gui_forms_core PRIVATE stx_skia::blit)


# Every test carries one area label (cmake/TestAreas.cmake, tools/test_areas.json).


# Floating-point contraction. Clang's default fuses a * b + c within an
# expression where the target has a fused multiply-add, which arm64 always has
# and the x86-64 baseline never does, so the same source gives different bits
# on the two. The owner's ruling of 2026-11-01 turned contraction off in every
# first-party target; the ruling of 2026-11-16 keeps that for referencing only
# ("turn it off for referencing, and leave it on for actual deployment"):
# - GUI_FORMS_REFERENCE_ARITHMETIC ON (reference and conformance builds):
#   every target this directory defines gets -ffp-contract=off and the
#   definition GUI_FORMS_REFERENCE_ARITHMETIC, which the raster, engine,
#   material, theme-kernel and effect sources test to add
#   `#pragma clang fp contract(off)` as well;
# - OFF (deployment): neither, so those paths contract as the compiler
#   chooses, and their bytes may differ between CPUs by a step where a
#   fused multiply-add rounds differently.
# Gradient colours are the same either way: they interpolate in linear light
# in integers (gui_forms/types/linear_light/linear_light.hpp).
# A few sources keep contraction off in every build, listed with their reasons
# after the loop below: the value paths, whose results are numbers (parsed
# text, layout lengths, theme values, motion samples), not pixels. The
# transcendental functions are STXlib's (stxlib/math.hpp), compiled unfused
# under STXlib's own flags whatever this option says.
# A kernel that wants fusion spells it std::fma, so the choice is visible and
# gives the same bits everywhere. The stx libraries (stx_zlib, stx_png,
# stx_rtf2md, stx_vorbis) set -ffp-contract=off on their own targets
# in their own build, and stx_skia on its library, in every build: the stx
# package is built apart (cmake/stx_package/) and does not read this option;
# its raster pipeline's explicit fused stages are the FMA log's entries.
# One static test runtime for the test programs that use only the toolkit's
# own libraries, before the options below read their links
# (cmake/TestRuntime.cmake).
include(cmake/Hardening.cmake)
# The sanitized and checked-borrow trees' libc++ hardening is public on
# gui_forms_core, so the tests and consumers built against the tree trap
# the same way (cmake/Hardening.cmake, GUI_FORMS_LIBCXX_HARDENING).
if(GUI_FORMS_LIBCXX_HARDENING_PUBLIC)
    target_compile_definitions(gui_forms_core PUBLIC ${GUI_FORMS_LIBCXX_HARDENING_DEFINITION})
endif()
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    get_property(gui_forms_first_party_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
    foreach(gui_forms_first_party_target IN LISTS gui_forms_first_party_targets)
        get_target_property(gui_forms_target_type ${gui_forms_first_party_target} TYPE)
        if(gui_forms_target_type MATCHES "^(STATIC_LIBRARY|SHARED_LIBRARY|MODULE_LIBRARY|OBJECT_LIBRARY|EXECUTABLE)$")
            if(GUI_FORMS_REFERENCE_ARITHMETIC)
                # The library's own arithmetic: kept out of the module's
                # export (cmake/Module.cmake), as the hardening is.
                target_compile_options(${gui_forms_first_party_target} PRIVATE
                    $<BUILD_INTERFACE:$<$<COMPILE_LANGUAGE:C,CXX,OBJC,OBJCXX>:-ffp-contract=off>>)
                target_compile_definitions(${gui_forms_first_party_target} PRIVATE
                    GUI_FORMS_REFERENCE_ARITHMETIC=1)
            endif()
            # Hardening and the warning level (cmake/Hardening.cmake, D11).
            gui_forms_harden_target(${gui_forms_first_party_target} ${gui_forms_target_type})
            # Warnings are failures (owner, 2026-11-17) for the library and its
            # programs; gui_forms_tests turns them on for the tests. Only in
            # this build ($<BUILD_INTERFACE:>): the install export copies a
            # module target's own compile options, private ones included,
            # into IMPORTED_CXX_MODULES_COMPILE_OPTIONS, and a consumer
            # compiles the interface unit of `import gui_forms;` with them
            # (cmake/Module.cmake). An exported -Werror made CMake's own
            # flags fatal there: CMake 3.28 to 3.x adds --precompile to its
            # `-c` compile rule for the BMI, and Clang reports the `-c` as
            # unused (STXC audit J5).
            if(GUI_FORMS_WARNINGS_AS_ERRORS)
                # A #warning is a deliberate notice (the unverified effect
                # programs say so on purpose): it stays a warning.
                target_compile_options(${gui_forms_first_party_target} PRIVATE
                    $<BUILD_INTERFACE:$<$<COMPILE_LANGUAGE:C,CXX,OBJC,OBJCXX>:-Werror>>
                    $<BUILD_INTERFACE:$<$<COMPILE_LANGUAGE:C,CXX,OBJC,OBJCXX>:-Wno-error=\#warnings>>)
            endif()
            # A view (std::string_view, std::span) bound or assigned to a
            # temporary dangles: PartPaint::text twice held a temporary
            # std::string (CorrespondenceView, PropertyList) and painting read
            # freed memory. Clang reports these on by default; here they fail
            # the build. A value assigned to itself is never meant: a property
            # forwarder whose parameter shadowed its cell
            # (`set_visible(bool visible) { visible = visible; }`) stored
            # nothing and the Gallery hid nothing. -Wself-assign is off by
            # default; here it fails the build. The whole -Wdangling group
            # fails it too (roadmap item 12, the lifetimebound gate): a
            # temporary passed to a GUI_FORMS_LIFETIMEBOUND parameter whose
            # result outlives the statement, a returned address of a local,
            # a view member bound to a temporary (tools/check_lifetimebound.py
            # holds every view-returning function to its annotation).
            if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
                target_compile_options(${gui_forms_first_party_target} PRIVATE
                    $<BUILD_INTERFACE:$<$<COMPILE_LANGUAGE:CXX,OBJCXX>:-Werror=dangling
                        -Werror=self-assign -Werror=self-assign-field>>)
                # Code no path reaches is a defect, not a style (STXC D1, CERT
                # MSC12-C): a `return false;` after a try whose every path
                # had returned hid that the function's last word was
                # elsewhere. -Wunreachable-code-return is not in the base
                # group; both fail the build.
                target_compile_options(${gui_forms_first_party_target} PRIVATE
                    $<BUILD_INTERFACE:$<$<COMPILE_LANGUAGE:C,CXX,OBJC,OBJCXX>:-Werror=unreachable-code
                        -Werror=unreachable-code-return>>)
                # A variable-length array is a stack object whose extent no type
                # holds (the canary-free design, notes integrity
                # GUI_FORMS_CANARY_FREE.md, fix 9): none is written today, and
                # -Werror=vla keeps it so. alloca is banned by
                # tools/check_std_rules.py.
                target_compile_options(${gui_forms_first_party_target} PRIVATE
                    $<BUILD_INTERFACE:$<$<COMPILE_LANGUAGE:C,CXX,OBJC,OBJCXX>:-Werror=vla>>)
                # A [[nodiscard]] result dropped is a check skipped: a
                # delegate's call returns whether its caller survived the
                # target (event/delegate/delegate.hpp), and the call-out
                # forms return the same; a raise that drops it would go on
                # in a destroyed caller. It fails the build.
                target_compile_options(${gui_forms_first_party_target} PRIVATE
                    $<BUILD_INTERFACE:$<$<COMPILE_LANGUAGE:CXX,OBJCXX>:-Werror=unused-result>>)
            endif()
        endif()
    endforeach()
    # Contraction off in every build, whatever GUI_FORMS_REFERENCE_ARITHMETIC
    # says (each source also carries the Clang pragma; GCC reads only the flag):
    # - engine_expression and theme_value: theme values and expressions, the
    #   same text giving the same number on every host;
    # - value_text: a ValueBar's typed value, parsed as the expression engine
    #   computes;
    # - scrub_gesture: a pointer script's scrubbed values;
    # - layout_style_reader: layout lengths, which place edges and hit tests;
    # - theme_motion_lowering and motion_value: motion parameters and samples,
    #   whose settling decides when an animation ends.
    set_source_files_properties(
        src/core/theme/engine_expression/engine_expression.cpp
        src/core/theme_language/value/theme_value.cpp
        src/controls/range_control/value_bar/value_text.cpp
        src/core/drag_engine/scrub_gesture.cpp
        src/core/layout/style_reader/layout_style_reader.cpp
        src/core/theme_language/motion/theme_motion_lowering.cpp
        src/core/engine/motion_value/motion_value.cpp
        PROPERTIES COMPILE_OPTIONS -ffp-contract=off)
endif()

# GUIForms::Guest (cmake/Guest.cmake, docs/user/guest-ui.md): GUI.Forms as a
# guest UI, a static library an embedder links into its own module with
# gui_forms_guest_module. It holds GuestSurface and the module's guest
# bookkeeping, and links the engine and the one desktop host of the platform,
# whose guest half is compiled in a guest build only.
if(GUI_FORMS_GUEST)
    # The host: Windows' and X11's are linked from their libraries; macOS'
    # is compiled into each module (gui_forms_guest_module), with the
    # module's own Objective-C class prefix.
    set(_gf_guest_host "")
    foreach(_gf_candidate IN ITEMS gui_forms_host_windows gui_forms_host_linux)
        if(TARGET ${_gf_candidate})
            set(_gf_guest_host ${_gf_candidate})
        endif()
    endforeach()
    if(_gf_guest_host STREQUAL "" AND NOT TARGET gui_forms_host_macos)
        message(FATAL_ERROR "GUI_FORMS_GUEST needs a desktop host (Windows, macOS or X11)")
    endif()
    add_library(gui_forms_guest STATIC
        src/host/guest/guest_surface.cpp
        src/host/guest/guest_module.cpp)
    add_library(GUIForms::Guest ALIAS gui_forms_guest)
    set_target_properties(gui_forms_guest PROPERTIES EXPORT_NAME Guest OUTPUT_NAME gui_forms_guest)
    target_include_directories(gui_forms_guest PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
    target_compile_features(gui_forms_guest PUBLIC cxx_std_20)
    target_compile_definitions(gui_forms_guest PUBLIC GUI_FORMS_GUEST_BUILD=1)
    target_link_libraries(gui_forms_guest
        PUBLIC ${_gf_guest_host} gui_forms_controls gui_forms_skia gui_forms_core GUIForms::Threading
               stxlib::state)
endif()

# Function tracing (above; cmake/FunctionTrace.cmake): -fstx-trace and the
# trace runtime, together, for every target defined since the option, then
# the guard that nothing here is traced without the runtime. Before the test
# cache's description, which records each target's links as they are now.
if(GUI_FORMS_FUNCTION_TRACE)
    gui_forms_trace_targets("${CMAKE_CURRENT_SOURCE_DIR}" EXCEPT ${_gf_untraced_targets} RESULT _gf_traced)
    if(_gf_traced)
        # Reading the trace adds nothing to it.
        set_source_files_properties(src/core/diagnostics/function_trace/function_trace_summary.cpp PROPERTIES
            COMPILE_OPTIONS -fno-stx-trace)
    endif()
endif()
gui_forms_check_function_trace("${CMAKE_CURRENT_SOURCE_DIR}")

# The test cache's description, after the last target (cmake/TestCache.cmake).
gui_forms_describe_test_cache()

# GUI.Forms' own demo and demonstrator programs (every executable that runs
# its window through a desktop host library, the Gallery included) put their
# C++ allocations on STXlib's allocator (owner, 2026-11-24). Under a
# sanitizer the replacement leaves itself out, so the toolchain's operator new
# stays (program_allocator_replacement.cpp).
get_property(_gf_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
foreach(_gf_target IN LISTS _gf_targets)
    get_target_property(_gf_type ${_gf_target} TYPE)
    get_target_property(_gf_links ${_gf_target} LINK_LIBRARIES)
    if(_gf_type STREQUAL "EXECUTABLE" AND _gf_links MATCHES "(^|;)gui_forms_host_(macos|linux|windows)(;|$)")
        gui_forms_use_library_allocator(${_gf_target})
    endif()
endforeach()

# The demonstrators: every program that runs its window through a desktop host
# library directly (host::run_macos, run_windows, run_linux). tools/ci_build.py
# starts each with --mcp-fcfs and expects it to serve MCP (tools/check_mcp_launch.py),
# reading their paths from demonstrators.txt in the build tree. Until 1.0.1 none
# did, and no check noticed.
if(GUI_FORMS_MCP AND NOT GUI_FORMS_HIGH_INTEGRITY AND TARGET gui_forms_automation)
    get_property(_gf_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
    set(_gf_demonstrators "")
    foreach(_gf_target IN LISTS _gf_targets)
        get_target_property(_gf_type ${_gf_target} TYPE)
        get_target_property(_gf_excluded ${_gf_target} EXCLUDE_FROM_ALL)
        get_target_property(_gf_links ${_gf_target} LINK_LIBRARIES)
        if(_gf_type STREQUAL "EXECUTABLE" AND NOT _gf_excluded
           AND _gf_links MATCHES "(^|;)gui_forms_host_(macos|linux|windows)(;|$)")
            string(APPEND _gf_demonstrators "$<TARGET_FILE:${_gf_target}>\n")
        endif()
    endforeach()
    file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/demonstrators.txt" CONTENT "${_gf_demonstrators}")
endif()

# Where this native build's build-time tools are, for a cross build's
# GUI_FORMS_HOST_TOOLS_DIR (cmake/HostTools.cmake): <build>/gui_forms_host_tools.cmake.
gui_forms_write_host_tools()
