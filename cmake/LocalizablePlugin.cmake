# The localizable-literal Clang plugin (tools/localizable_plugin): it records
# every string literal passed to a GUI_FORMS_LOCALIZABLE parameter or field in
# a table in the object file, which gui_forms::localizable_literals() reads
# back at run time. The toolkit builds it against the compiler's own LLVM and
# Clang headers (an ExternalProject, so none of this project's toolchain
# flags, runtime or sanitizers reach a library the compiler loads), compiles
# its own programs with it (gui_forms_compile_with_localizable_plugin), and
# installs it for the package's consumers (cmake/GUIFormsConfig.cmake.in).
# On Linux that keeps the plugin on the distribution's libstdc++, which the
# compiler it loads into links (the pinned LLVM release archive's clang), while the toolkit
# itself builds against libc++ 23 (cmake/llvm.cmake).
#
# The plugin needs only LLVM 23's and Clang 23's headers under
# GUI_FORMS_LLVM_ROOT (about 400 files, listed by tools/localizable_plugin/
# header_closure.py) and, on Windows, the import libraries of the
# libclang-cpp and libLLVM-23 DLLs the compiler loads; no CMake package
# (Homebrew llvm@23; on Linux llvm-23-dev and libclang-23-dev). On Windows
# the pinned LLVM release (template_harness harness/windows_toolchain.json)
# keeps no LLVM headers and its clang.exe loads no shared LLVM, so the plugin
# is skipped there. The
# headers can still be present but unusable, so the main configure proves the
# plugin usable before relying on it: it configures and builds the plugin
# project and compiles a probe unit with it, and the build uses the plugin
# only when all three succeed.
# Otherwise the build goes on without the plugin and says so in one status
# line; the plugin's own configure never fails the main build.

option(GUI_FORMS_LOCALIZABLE_PLUGIN
       "Build the Clang plugin that records localizable string literals, and compile the toolkit's programs with it"
       ON)
# The plugin's second pass verifies effect programs (tools/localizable_plugin/
# effect_pass.cpp; gui_forms/engine/effect/effect.hpp). Switching it off, or
# a toolchain that cannot load the plugin, still builds the effects, but
# unverified: configure warns naming the targets, each file that registers
# effects prints a #warning, and the registry labels them unverified and
# counts them (EffectRegistry::unverified_count). Not recommended.
option(GUI_FORMS_EFFECT_VERIFY
       "Verify effect programs with the gui_forms Clang plugin's effect pass (OFF builds them unverified)"
       ON)
# C-10 (owner, 2026-11-08): Linux CI installs LLVM's and Clang's development
# headers and sets this, so a toolchain that cannot verify the effects fails
# the configure there instead of building them labelled unverified.
option(GUI_FORMS_EFFECT_VERIFY_REQUIRED
       "Fail the configure when effect programs cannot be verified (Linux CI sets it)"
       OFF)
# C-12 (owner, 2026-11-08): with the MSVC command line the compiler must be
# clang-cl, which takes the plugin's driver options behind /clang:. Plain
# cl.exe cannot load the plugin and is refused for effect sources
# (gui_forms_verify_effects).
# STXC G3 (ledger B3): the plugin's cast pass (tools/localizable_plugin/
# cast_pass.hpp) checks every first-party pointer cast left after the cast
# zone gate (tools/check_casts.py) against the house rule's aliasing and
# constness parts, failing the compile on a provable violation. It runs on
# every toolkit compile while the plugin is usable; it adds a walk of the
# unit's casts to the compile and nothing to the object.
option(GUI_FORMS_CAST_CHECK
       "Check first-party pointer casts with the gui_forms Clang plugin's cast pass (STXC G3)"
       ON)
set(GUI_FORMS_CLANG_DRIVER_PREFIX "")
if(CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    set(GUI_FORMS_CLANG_DRIVER_PREFIX "/clang:")
endif()
set(GUI_FORMS_LLVM_ROOT "" CACHE PATH
    "The LLVM 23 prefix holding include/llvm and include/clang for the plugin (default: the compiler's ..)")

# Configures and builds the plugin project in plugin_dir/build, then compiles
# a probe unit with the result. Sets `result` in the caller to TRUE when the
# compiler loaded the plugin and it recorded the probe's literal, and to
# FALSE otherwise; `reason` names the first step that failed. The steps'
# output goes to plugin_dir/probe.log. The probe starts from an empty
# plugin_dir/build and no plugin: a cache left by another compiler or
# package would be wiped by CMake on reconfigure, dropping the -D arguments
# (the macOS minimum among them). A successful probe leaves the configured
# and built plugin project in place, where the ExternalProject below finds
# it up to date.
function(_gui_forms_probe_localizable_plugin plugin_dir plugin_path result reason)
    set(_gf_log "${plugin_dir}/probe.log")
    file(REMOVE_RECURSE "${plugin_dir}/build")
    file(REMOVE "${plugin_path}")
    file(MAKE_DIRECTORY "${plugin_dir}/build")
    set(_gf_generator_arguments -G "${CMAKE_GENERATOR}")
    if(CMAKE_MAKE_PROGRAM)
        list(APPEND _gf_generator_arguments "-DCMAKE_MAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}")
    endif()
    execute_process(
        COMMAND "${CMAKE_COMMAND}" -S "${CMAKE_CURRENT_SOURCE_DIR}/tools/localizable_plugin"
                -B "${plugin_dir}/build" ${_gf_generator_arguments} ${ARGN}
        RESULT_VARIABLE _gf_status OUTPUT_VARIABLE _gf_output ERROR_VARIABLE _gf_output)
    file(WRITE "${_gf_log}" "configure (exit ${_gf_status}):\n${_gf_output}\n")
    if(NOT _gf_status EQUAL 0)
        set(${result} FALSE PARENT_SCOPE)
        set(${reason} "its project does not configure with these LLVM headers" PARENT_SCOPE)
        return()
    endif()
    execute_process(
        COMMAND "${CMAKE_COMMAND}" --build "${plugin_dir}/build"
        RESULT_VARIABLE _gf_status OUTPUT_VARIABLE _gf_output ERROR_VARIABLE _gf_output)
    file(APPEND "${_gf_log}" "build (exit ${_gf_status}):\n${_gf_output}\n")
    if(NOT _gf_status EQUAL 0 OR NOT EXISTS "${plugin_path}")
        set(${result} FALSE PARENT_SCOPE)
        set(${reason} "it does not build against these LLVM headers" PARENT_SCOPE)
        return()
    endif()
    # The probe unit marks its own parameter, so it needs no GUI.Forms header.
    set(_gf_probe_source "${plugin_dir}/probe.cpp")
    set(_gf_probe_object "${plugin_dir}/probe${CMAKE_CXX_OUTPUT_EXTENSION}")
    file(WRITE "${_gf_probe_source}"
         "void gui_forms_probe_set_text([[clang::annotate(\"gui_forms.localizable:text\")]] const char* text);\n"
         "void gui_forms_probe() { gui_forms_probe_set_text(\"GUIFormsLocalizableProbe\"); }\n")
    file(REMOVE "${_gf_probe_object}")
    # clang-cl spells the standard, the compile and the output its own way.
    if(GUI_FORMS_CLANG_DRIVER_PREFIX)
        set(_gf_probe_command "${CMAKE_CXX_COMPILER}" /std:c++20 "/clang:-fplugin=${plugin_path}"
            "/clang:-fplugin-arg-gui_forms_localizable-root=${plugin_dir}"
            /c "${_gf_probe_source}" "/Fo${_gf_probe_object}")
    else()
        set(_gf_probe_command "${CMAKE_CXX_COMPILER}" -std=c++20 "-fplugin=${plugin_path}"
            "-fplugin-arg-gui_forms_localizable-root=${plugin_dir}"
            -c "${_gf_probe_source}" -o "${_gf_probe_object}")
    endif()
    execute_process(
        COMMAND ${_gf_probe_command}
        RESULT_VARIABLE _gf_status OUTPUT_VARIABLE _gf_output ERROR_VARIABLE _gf_output)
    file(APPEND "${_gf_log}" "probe compile (exit ${_gf_status}):\n${_gf_output}\n")
    if(NOT _gf_status EQUAL 0 OR NOT EXISTS "${_gf_probe_object}")
        set(${result} FALSE PARENT_SCOPE)
        set(${reason} "the compiler cannot load it" PARENT_SCOPE)
        return()
    endif()
    # The table's note name and the recorded literal are both in the object.
    file(STRINGS "${_gf_probe_object}" _gf_note_names REGEX "GUIForms")
    file(STRINGS "${_gf_probe_object}" _gf_literals REGEX "GUIFormsLocalizableProbe")
    if(NOT _gf_note_names OR NOT _gf_literals)
        set(${result} FALSE PARENT_SCOPE)
        set(${reason} "the compiler loads it but it records no table" PARENT_SCOPE)
        return()
    endif()
    set(${result} TRUE PARENT_SCOPE)
    set(${reason} "" PARENT_SCOPE)
endfunction()

# The gui_forms source tree, wherever this file is included from
# (gui_forms_tests includes it from the test cache's source tree).
get_filename_component(_GUI_FORMS_PLUGIN_SOURCE_DIR "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)

# The tree `source` as the plugin should see it: relative to the build tree
# under Ninja, which runs every compile there (so ccache can share objects
# between worktrees), absolute otherwise; see
# gui_forms_compile_with_localizable_plugin below.
function(_gui_forms_plugin_root result source)
    set(_gf_root "${source}")
    if(CMAKE_GENERATOR MATCHES "Ninja")
        file(REAL_PATH "${CMAKE_BINARY_DIR}" _gf_binary_real)
        file(REAL_PATH "${source}" _gf_source_real)
        file(RELATIVE_PATH _gf_root "${_gf_binary_real}" "${_gf_source_real}")
        if(_gf_root STREQUAL "")
            set(_gf_root ".")
        endif()
    endif()
    set(${result} "${_gf_root}" PARENT_SCOPE)
endfunction()

# The options that load the plugin's cast pass (gui_forms_casts) for the
# files under ROOT's DIRECTORIES, apart from those under its SKIPPED ones.
# Without arguments for gui_forms_localizable the literal pass stays out of
# these compiles.
function(_gui_forms_cast_pass_flags result plugin_path prefix)
    cmake_parse_arguments(PARSE_ARGV 3 _gf "" "ROOT" "DIRECTORIES;SKIPPED")
    _gui_forms_plugin_root(_gf_root "${_gf_ROOT}")
    set(_gf_flags "${prefix}-fplugin=${plugin_path}" "${prefix}-fplugin-arg-gui_forms_casts-root=${_gf_root}")
    foreach(_gf_dir IN LISTS _gf_DIRECTORIES)
        list(APPEND _gf_flags "${prefix}-fplugin-arg-gui_forms_casts-dir=${_gf_dir}")
    endforeach()
    foreach(_gf_dir IN LISTS _gf_SKIPPED)
        list(APPEND _gf_flags "${prefix}-fplugin-arg-gui_forms_casts-skip=${_gf_dir}")
    endforeach()
    set(${result} "${_gf_flags}" PARENT_SCOPE)
endfunction()

# Loads the cast pass into every C++ and Objective-C++ compile from here
# down. It checks the toolkit's own directories and skips the host-surface
# zones, which the house rule exempts, and the vendored Skia (the same ones
# tools/cast_zones.toml names).
#
# This build's only ($<BUILD_INTERFACE:>), like every plugin option here: a
# directory's options become each target's own, and the install export
# copies the module target's own options, private ones included, into
# IMPORTED_CXX_MODULES_COMPILE_OPTIONS (cmake/Module.cmake). Exported, they
# made every consumer's compile of the installed gui_forms.cppm load the
# plugin from this build tree, which fails wherever that tree is gone
# (gui_forms_tests#12; tools/check_installed_prefix.py now fails the install).
function(_gui_forms_check_casts plugin_path prefix)
    _gui_forms_cast_pass_flags(_gf_flags "${plugin_path}" "${prefix}" ROOT "${_GUI_FORMS_PLUGIN_SOURCE_DIR}"
        DIRECTORIES src include lab demo examples file_manager_demoboard
        SKIPPED src/surface src/host/linux src/abi src/render/skia/skia)
    add_compile_options("$<BUILD_INTERFACE:$<$<COMPILE_LANGUAGE:CXX,OBJCXX>:${_gf_flags}>>")
    # Every compile loads the plugin, which the build may be rebuilding
    # (BUILD_ALWAYS below): once the directory is read, each target that
    # compiles waits for it.
    cmake_language(DEFER CALL _gui_forms_wait_for_plugin "${CMAKE_CURRENT_SOURCE_DIR}")
    message(STATUS "GUI.Forms cast pass (STXC G3): on")
endfunction()

# Makes each compiling target defined in `directory` and below depend on
# the plugin's build.
function(_gui_forms_wait_for_plugin directory)
    get_property(_gf_targets DIRECTORY "${directory}" PROPERTY BUILDSYSTEM_TARGETS)
    foreach(_gf_target IN LISTS _gf_targets)
        get_target_property(_gf_type ${_gf_target} TYPE)
        if(_gf_type MATCHES "^(EXECUTABLE|STATIC_LIBRARY|SHARED_LIBRARY|MODULE_LIBRARY|OBJECT_LIBRARY)$")
            add_dependencies(${_gf_target} gui_forms_localizable_plugin)
        endif()
    endforeach()
    get_property(_gf_subdirectories DIRECTORY "${directory}" PROPERTY SUBDIRECTORIES)
    foreach(_gf_subdirectory IN LISTS _gf_subdirectories)
        _gui_forms_wait_for_plugin("${_gf_subdirectory}")
    endforeach()
endfunction()

set(GUI_FORMS_LOCALIZABLE_PLUGIN_PATH "")
if(GUI_FORMS_LOCALIZABLE_PLUGIN)
    # The plugin finds LLVM's and Clang's headers (and on Windows the
    # import libraries) under one prefix (tools/localizable_plugin/
    # CMakeLists.txt); no CMake package is loaded.
    set(_gf_llvm_root "${GUI_FORMS_LLVM_ROOT}")
    if(NOT _gf_llvm_root)
        get_filename_component(_gf_compiler "${CMAKE_CXX_COMPILER}" REALPATH)
        get_filename_component(_gf_compiler_dir "${_gf_compiler}" DIRECTORY)
        get_filename_component(_gf_llvm_root "${_gf_compiler_dir}/.." ABSOLUTE)
    endif()
    set(_gf_plugin_dir "${CMAKE_CURRENT_BINARY_DIR}/localizable_plugin")
    # The plugin is a module of the host's compiler, built by a host project
    # (no toolchain file is passed to it): a cross build names it with the
    # host's module suffix, not the target's (.dll for Windows), and gives it
    # the host's macOS settings.
    set(_gf_plugin_suffix "${CMAKE_SHARED_MODULE_SUFFIX}")
    set(_gf_plugin_host_apple ${APPLE})
    if(CMAKE_CROSSCOMPILING)
        if(CMAKE_HOST_WIN32)
            set(_gf_plugin_suffix ".dll")
        else()
            set(_gf_plugin_suffix ".so")
        endif()
        set(_gf_plugin_host_apple ${CMAKE_HOST_APPLE})
    endif()
    set(_gf_plugin_path "${_gf_plugin_dir}/gui_forms_localizable${_gf_plugin_suffix}")
    set(_gf_plugin_arguments
        "-DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}"
        "-DGUI_FORMS_LLVM_ROOT=${_gf_llvm_root}"
        "-DCMAKE_BUILD_TYPE=Release"
        # Empty on purpose: the sanitizer tree's CXXFLAGS and LDFLAGS
        # (template_harness sanitizer_options on macOS) would otherwise
        # instrument the plugin, and an ASan runtime cannot be dlopened into
        # an uninstrumented compiler ("interceptors are not working"). A -D
        # value replaces the environment's initial flags.
        "-DCMAKE_CXX_FLAGS="
        "-DCMAKE_MODULE_LINKER_FLAGS="
        "-DCMAKE_SHARED_LINKER_FLAGS="
        "-DCMAKE_LIBRARY_OUTPUT_DIRECTORY=${_gf_plugin_dir}")
    if(APPLE AND NOT CMAKE_CROSSCOMPILING)
        # The installed plugin is held to the package's macOS minimum
        # (template_harness audit_macos_minimum.py) like every other library.
        list(APPEND _gf_plugin_arguments
            "-DCMAKE_OSX_SYSROOT=${CMAKE_OSX_SYSROOT}"
            "-DCMAKE_OSX_DEPLOYMENT_TARGET=${CMAKE_OSX_DEPLOYMENT_TARGET}"
            "-DCMAKE_OSX_ARCHITECTURES=${CMAKE_HOST_SYSTEM_PROCESSOR}")
    elseif(_gf_plugin_host_apple)
        # A cross build on a Mac, for macOS too (STXlib's cmake/
        # macos-from-linux.cmake): the host project finds the SDK itself.
        list(APPEND _gf_plugin_arguments "-DCMAKE_OSX_ARCHITECTURES=${CMAKE_HOST_SYSTEM_PROCESSOR}")
    endif()
    # A probe that succeeded is not repeated while its inputs stay the same;
    # a failed one is repeated at every configure, so installing the package
    # takes effect without clearing the cache.
    string(JOIN "|" _gf_probe_key "${CMAKE_GENERATOR}" ${_gf_plugin_arguments})
    set(_gf_usable FALSE)
    set(_gf_reason "")
    if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang" OR NOT CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 23
       OR NOT CMAKE_CXX_COMPILER_VERSION VERSION_LESS 24)
        set(_gf_reason "the compiler is not Clang 23")
    elseif(NOT EXISTS "${_gf_llvm_root}/include/llvm/Config/llvm-config.h")
        set(_gf_reason "there is no llvm/Config/llvm-config.h in ${_gf_llvm_root}/include")
    elseif(GUI_FORMS_LOCALIZABLE_PLUGIN_PROBED STREQUAL _gf_probe_key AND EXISTS "${_gf_plugin_path}")
        set(_gf_usable TRUE)
    else()
        _gui_forms_probe_localizable_plugin("${_gf_plugin_dir}" "${_gf_plugin_path}" _gf_usable _gf_reason
                                            ${_gf_plugin_arguments})
    endif()
    if(_gf_usable)
        set(GUI_FORMS_LOCALIZABLE_PLUGIN_PROBED "${_gf_probe_key}" CACHE INTERNAL
            "Inputs of the last successful localizable-literal plugin probe")
    else()
        unset(GUI_FORMS_LOCALIZABLE_PLUGIN_PROBED CACHE)
    endif()
    if(NOT _gf_usable)
        message(STATUS "GUI.Forms localizable-literal plugin: skipped, ${_gf_reason} "
                       "(see ${_gf_plugin_dir}/probe.log; GUI_FORMS_LLVM_ROOT names another LLVM prefix)")
    else()
        include(ExternalProject)
        set(GUI_FORMS_LOCALIZABLE_PLUGIN_PATH "${_gf_plugin_path}")
        # BUILD_ALWAYS: the sub-build is up to date in a moment, and an edit
        # to the plugin rebuilds it and, through OBJECT_DEPENDS, everything
        # compiled with it. The probe already configured BINARY_DIR with
        # the same arguments and generator.
        ExternalProject_Add(gui_forms_localizable_plugin
            SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/tools/localizable_plugin"
            BINARY_DIR "${_gf_plugin_dir}/build"
            CMAKE_ARGS ${_gf_plugin_arguments}
            BUILD_ALWAYS ON
            INSTALL_COMMAND ""
            BUILD_BYPRODUCTS "${GUI_FORMS_LOCALIZABLE_PLUGIN_PATH}")
        # The Windows SDK does not carry the plugin (coordinator, 2026-11-23,
        # from Shadow's question 1): the pinned CI toolchain has no
        # mingw-w64-clang-x86_64-llvm, so no published Windows SDK ever held
        # it, and a plugin built where the package is present imports
        # libc++.dll, which no SDK DLL may (check_windows_sdk_imports). It
        # cannot link libc++ statically instead: it runs inside clang.exe and
        # shares that process's libc++ and LLVM objects. The build still
        # compiles the toolkit with it there.
        if(NOT WIN32)
            install(FILES "${GUI_FORMS_LOCALIZABLE_PLUGIN_PATH}" DESTINATION ${CMAKE_INSTALL_LIBDIR}/gui_forms)
        endif()
        message(STATUS "GUI.Forms localizable-literal plugin: ${GUI_FORMS_LOCALIZABLE_PLUGIN_PATH}")
        if(GUI_FORMS_CAST_CHECK)
            _gui_forms_check_casts("${GUI_FORMS_LOCALIZABLE_PLUGIN_PATH}" "${GUI_FORMS_CLANG_DRIVER_PREFIX}")
        endif()
    endif()
endif()

# Compiles the C++ sources of `target` (and, with SOURCES, only those) with
# the plugin, recording file names relative to the source tree. Does nothing
# when the plugin is not built.
function(gui_forms_compile_with_localizable_plugin target)
    cmake_parse_arguments(PARSE_ARGV 1 _gf "" "" "SOURCES")
    get_property(_gf_plugin_path GLOBAL PROPERTY GUI_FORMS_LOCALIZABLE_PLUGIN_PATH)
    if(NOT _gf_plugin_path)
        return()
    endif()
    get_property(_gf_prefix GLOBAL PROPERTY GUI_FORMS_CLANG_DRIVER_PREFIX)
    # Ninja runs every compile in the top build directory, where the plugin
    # takes a relative root from (it resolves it against the compiler's
    # working directory). ccache rewrites absolute paths below CCACHE_BASEDIR
    # but not inside a plugin argument, so an absolute root would keep two
    # worktrees from sharing any object compiled with the plugin. Other
    # generators compile in each target's own directory and keep it absolute.
    # From the real paths: the compiler resolves the root against its
    # working directory, which is the build tree's real path, so a tree
    # reached through a symbolic link (the M4's sanitizer trees on an
    # external drive) would otherwise get a root that names nothing and the
    # plugin would record absolute file names.
    _gui_forms_plugin_root(_gf_root "${CMAKE_SOURCE_DIR}")
    set(_gf_flags
        "${_gf_prefix}-fplugin=${_gf_plugin_path}"
        "${_gf_prefix}-fplugin-arg-gui_forms_localizable-root=${_gf_root}")
    if(NOT GUI_FORMS_EFFECT_VERIFY)
        list(APPEND _gf_flags "${_gf_prefix}-fplugin-arg-gui_forms_localizable-effects=off")
    endif()
    add_dependencies(${target} gui_forms_localizable_plugin)
    if(_gf_SOURCES)
        set(_gf_sources ${_gf_SOURCES})
        set_property(SOURCE ${_gf_sources} TARGET_DIRECTORY ${target} APPEND PROPERTY COMPILE_OPTIONS ${_gf_flags})
    else()
        get_target_property(_gf_sources ${target} SOURCES)
        # This build's only: never exported (_gui_forms_check_casts above).
        target_compile_options(${target} PRIVATE "$<BUILD_INTERFACE:$<$<COMPILE_LANGUAGE:CXX,OBJCXX>:${_gf_flags}>>")
    endif()
    # The compiler loads the plugin: a new plugin recompiles the sources.
    set_property(SOURCE ${_gf_sources} TARGET_DIRECTORY ${target} APPEND PROPERTY
                 OBJECT_DEPENDS "${_gf_plugin_path}")
endfunction()

# Compiles every C++ source of `target` with the plugin's cast pass over the
# files under ROOT's DIRECTORIES (gui_forms_tests' tests/cast_pass cases).
# Does nothing when the plugin is not built.
function(gui_forms_compile_with_cast_pass target)
    cmake_parse_arguments(PARSE_ARGV 1 _gf "" "ROOT" "DIRECTORIES")
    get_property(_gf_plugin_path GLOBAL PROPERTY GUI_FORMS_LOCALIZABLE_PLUGIN_PATH)
    if(NOT _gf_plugin_path)
        return()
    endif()
    get_property(_gf_prefix GLOBAL PROPERTY GUI_FORMS_CLANG_DRIVER_PREFIX)
    _gui_forms_cast_pass_flags(_gf_flags "${_gf_plugin_path}" "${_gf_prefix}" ROOT "${_gf_ROOT}"
                               DIRECTORIES ${_gf_DIRECTORIES})
    target_compile_options(${target} PRIVATE "$<BUILD_INTERFACE:$<$<COMPILE_LANGUAGE:CXX,OBJCXX>:${_gf_flags}>>")
    get_target_property(_gf_sources ${target} SOURCES)
    set_property(SOURCE ${_gf_sources} TARGET_DIRECTORY ${target} APPEND PROPERTY
                 OBJECT_DEPENDS "${_gf_plugin_path}")
endfunction()

# Whether effect programs are verified in this build: the effect pass is on
# and the plugin is usable.
if(GUI_FORMS_EFFECT_VERIFY AND GUI_FORMS_LOCALIZABLE_PLUGIN_PATH)
    set(GUI_FORMS_EFFECTS_VERIFIED TRUE)
else()
    set(GUI_FORMS_EFFECTS_VERIFIED FALSE)
endif()
# The functions here read the plugin and the verification from global
# properties, not from this directory's variables: a consumer that adds
# GUI.Forms with add_subdirectory calls them from a directory where those
# are not set.
set_property(GLOBAL PROPERTY GUI_FORMS_LOCALIZABLE_PLUGIN_PATH "${GUI_FORMS_LOCALIZABLE_PLUGIN_PATH}")
set_property(GLOBAL PROPERTY GUI_FORMS_CLANG_DRIVER_PREFIX "${GUI_FORMS_CLANG_DRIVER_PREFIX}")
set_property(GLOBAL PROPERTY GUI_FORMS_EFFECTS_VERIFIED "${GUI_FORMS_EFFECTS_VERIFIED}")

# Compiles `SOURCES` of `target`, the files that register effect programs,
# with the plugin's effect pass, which fails the compile on any effect that
# breaks the rules or its budgets and records a verification for each that
# passes. Without the pass the sources compile with GUI_FORMS_EFFECTS_UNVERIFIED
# defined (each prints its #warning) and configure warns naming the target,
# or fails when GUI_FORMS_EFFECT_VERIFY_REQUIRED is on. Plain cl.exe is
# refused whatever the options (C-12): only clang-cl can load the pass.
function(gui_forms_verify_effects target)
    cmake_parse_arguments(PARSE_ARGV 1 _gf "" "" "SOURCES")
    string(JOIN ", " _gf_files ${_gf_SOURCES})
    if(MSVC AND NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        message(FATAL_ERROR "GUI.Forms effects in ${target} (${_gf_files}) must be compiled with clang-cl "
                            "(LLVM 23), not cl.exe: only Clang can load the effect pass that bounds them. "
                            "Use the Visual Studio generator's ClangCL toolset (-T ClangCL) or set "
                            "CMAKE_CXX_COMPILER to clang-cl (docs/user/effect-verification.md).")
    endif()
    get_property(_gf_verified GLOBAL PROPERTY GUI_FORMS_EFFECTS_VERIFIED)
    if(_gf_verified)
        gui_forms_compile_with_localizable_plugin(${target} SOURCES ${_gf_SOURCES})
        return()
    endif()
    if(NOT GUI_FORMS_EFFECT_VERIFY)
        set(_gf_reason "GUI_FORMS_EFFECT_VERIFY is OFF")
    else()
        set(_gf_reason "the gui_forms Clang plugin is not usable with this toolchain")
    endif()
    if(GUI_FORMS_EFFECT_VERIFY_REQUIRED)
        message(FATAL_ERROR "GUI.Forms effects in ${target} (${_gf_files}) cannot be verified: ${_gf_reason}, "
                            "and GUI_FORMS_EFFECT_VERIFY_REQUIRED is on (see localizable_plugin/probe.log in "
                            "the build tree; on Debian and Ubuntu install llvm-23-dev and libclang-23-dev).")
    endif()
    message(WARNING "GUI.Forms effects in ${target} (${_gf_files}) are unverified: ${_gf_reason}, so their "
                    "bounds are not checked. They run, labelled unverified and counted by the effect registry.")
    set_property(SOURCE ${_gf_SOURCES} TARGET_DIRECTORY ${target} APPEND PROPERTY
                 COMPILE_DEFINITIONS GUI_FORMS_EFFECTS_UNVERIFIED)
endfunction()
