# Function tracing (stxlib/tracing.hpp; the compiler's -fstx-trace). A traced
# function tests its module's trace word as it begins and as it leaves and
# calls the trace entries; the word and the entries are STXlib's, in
# stxlib::boundary, when STXlib was built with them (the boundary's
# STXLIB_FUNCTION_TRACE). An object compiled with -fstx-trace therefore links
# only where stxlib::boundary is linked, and the flag and the runtime travel
# together, one call per target: gui_forms_trace_targets() gives each target
# -fstx-trace and links it to stxlib::boundary. Nothing adds the flag by
# directory (add_compile_options) or by CMAKE_<LANG>_FLAGS: those reach every
# target of the scope, and, through the test cache (cmake/TestCache.cmake),
# every program gui_forms_tests builds.
#
# gui_forms_check_function_trace() refuses a configure in which a target is
# compiled with -fstx-trace and does not reach the runtime. The GUI.Forms
# tree, its stx package (cmake/stx_package) and gui_forms_tests each call it
# after their last target; gui_forms_tests' function_trace_guard holds the
# cases it must refuse and the ones it must pass.

# Sets `output` to the target that holds the trace runtime (stxlib::boundary
# or, inside the tree that builds STXlib, stxlib_boundary), or to the empty
# string when there is none or it was built without tracing.
function(gui_forms_function_trace_runtime output)
    set(runtime "")
    foreach(candidate IN ITEMS stxlib::boundary stxlib_boundary)
        if(NOT TARGET ${candidate})
            continue()
        endif()
        get_target_property(aliased ${candidate} ALIASED_TARGET)
        if(aliased)
            set(candidate ${aliased})
        endif()
        get_target_property(traces ${candidate} STXLIB_FUNCTION_TRACE)
        if(traces)
            set(runtime ${candidate})
        endif()
        break()
    endforeach()
    set(${output} "${runtime}" PARENT_SCOPE)
endfunction()

# Sets `output` to the build-system targets of `directory` and of every
# directory below it.
function(gui_forms_directory_targets directory output)
    get_property(targets DIRECTORY "${directory}" PROPERTY BUILDSYSTEM_TARGETS)
    get_property(subdirectories DIRECTORY "${directory}" PROPERTY SUBDIRECTORIES)
    foreach(subdirectory IN LISTS subdirectories)
        gui_forms_directory_targets("${subdirectory}" below)
        list(APPEND targets ${below})
    endforeach()
    set(${output} ${targets} PARENT_SCOPE)
endfunction()

# Sets `output` to the imported targets of `directory` and of every
# directory below it that the calling directory can see, and `unseen` to
# the others. An imported target is visible in the directory that imports it
# and below, or everywhere when it is GLOBAL. Its properties can be read only
# from those directories, and the guard runs after they are finished, so an
# unseen one is never read (get_target_property on it stops the configure):
# Git::Git from a subdirectory's find_package(Git), for one.
function(_gui_forms_trace_imported_targets directory output unseen)
    get_property(targets DIRECTORY "${directory}" PROPERTY IMPORTED_TARGETS)
    set(visible "")
    set(hidden "")
    foreach(target IN LISTS targets)
        if(TARGET "${target}")
            list(APPEND visible "${target}")
        else()
            list(APPEND hidden "${target}")
        endif()
    endforeach()
    get_property(subdirectories DIRECTORY "${directory}" PROPERTY SUBDIRECTORIES)
    foreach(subdirectory IN LISTS subdirectories)
        _gui_forms_trace_imported_targets("${subdirectory}" below below_unseen)
        list(APPEND visible ${below})
        list(APPEND hidden ${below_unseen})
    endforeach()
    list(REMOVE_DUPLICATES visible)
    list(REMOVE_DUPLICATES hidden)
    set(${output} ${visible} PARENT_SCOPE)
    set(${unseen} ${hidden} PARENT_SCOPE)
endfunction()

# Sets `output` to `directory` and every directory below it.
function(_gui_forms_trace_directories directory output)
    set(directories "${directory}")
    get_property(subdirectories DIRECTORY "${directory}" PROPERTY SUBDIRECTORIES)
    foreach(subdirectory IN LISTS subdirectories)
        _gui_forms_trace_directories("${subdirectory}" below)
        list(APPEND directories ${below})
    endforeach()
    set(${output} ${directories} PARENT_SCOPE)
endfunction()

# Sets `output` to TRUE when `target` compiles code: a library or program
# whose sources include a C++ or Objective-C++ file, a C++ module set or
# another target's objects.
function(_gui_forms_trace_compiles_cxx target output)
    set(result FALSE)
    get_target_property(type ${target} TYPE)
    if(type MATCHES "^(STATIC_LIBRARY|SHARED_LIBRARY|MODULE_LIBRARY|EXECUTABLE|OBJECT_LIBRARY)$")
        get_target_property(sources ${target} SOURCES)
        get_target_property(module_sets ${target} CXX_MODULE_SETS)
        if("${sources}" MATCHES "\\.(cpp|cc|cxx|c\\+\\+|cppm|ixx|mm)($|;|>)"
           OR "${sources}" MATCHES "\\$<TARGET_OBJECTS:" OR module_sets)
            set(result TRUE)
        endif()
    endif()
    set(${output} ${result} PARENT_SCOPE)
endfunction()

# gui_forms_trace_targets(<directory> [EXCEPT <target>...]
#                         [EXCEPT_UNDER <source directory>...] [RESULT <variable>])
#
# Traces every target of `directory` and the directories below it that
# compiles C++ (above), except the targets named and those defined under the
# source directories named: each gets -fstx-trace for its C++ and
# Objective-C++ sources and links the trace runtime, privately, so that a
# static or object library hands the link (and not the flag) to whatever
# links it. Nothing is traced when the compiler has no -fstx-trace or
# STXlib's boundary holds no runtime. RESULT is set to TRUE when targets
# were traced, so the caller can leave single files out (-fno-stx-trace).
function(gui_forms_trace_targets directory)
    cmake_parse_arguments(PARSE_ARGV 1 arg "" "RESULT" "EXCEPT;EXCEPT_UNDER")
    set(traced FALSE)
    gui_forms_function_trace_runtime(runtime)
    if(NOT DEFINED GUI_FORMS_COMPILER_TRACES)
        include(CheckCXXCompilerFlag)
        check_cxx_compiler_flag(-fstx-trace GUI_FORMS_COMPILER_TRACES)
    endif()
    if(GUI_FORMS_COMPILER_TRACES AND NOT runtime STREQUAL "")
        set(traced TRUE)
        gui_forms_directory_targets("${directory}" targets)
        foreach(target IN LISTS targets)
            if(target IN_LIST arg_EXCEPT OR target STREQUAL runtime)
                continue()
            endif()
            get_target_property(source_dir ${target} SOURCE_DIR)
            set(excluded FALSE)
            foreach(under IN LISTS arg_EXCEPT_UNDER)
                cmake_path(IS_PREFIX under "${source_dir}" NORMALIZE inside)
                if(inside)
                    set(excluded TRUE)
                endif()
            endforeach()
            _gui_forms_trace_compiles_cxx(${target} compiles)
            if(excluded OR NOT compiles)
                continue()
            endif()
            set_property(TARGET ${target} APPEND PROPERTY COMPILE_OPTIONS
                "$<$<COMPILE_LANGUAGE:CXX,OBJCXX>:-fstx-trace>")
            set_property(TARGET ${target} APPEND PROPERTY LINK_LIBRARIES ${runtime})
            get_target_property(type ${target} TYPE)
            if(type MATCHES "^(STATIC_LIBRARY|OBJECT_LIBRARY)$")
                set_property(TARGET ${target} APPEND PROPERTY INTERFACE_LINK_LIBRARIES "$<LINK_ONLY:${runtime}>")
            endif()
        endforeach()
    endif()
    message(STATUS "GUI.Forms function tracing in ${directory}: ${traced}")
    if(arg_RESULT)
        set(${arg_RESULT} ${traced} PARENT_SCOPE)
    endif()
endfunction()

# Sets `output` to `item` without the generator expressions that only say
# where a link applies ($<LINK_ONLY:...>, $<BUILD_INTERFACE:...>,
# $<BUILD_LOCAL_INTERFACE:...>); any other expression is left as it is.
function(_gui_forms_trace_link_item item output)
    while(item MATCHES "^\\$<(LINK_ONLY|BUILD_INTERFACE|BUILD_LOCAL_INTERFACE):(.*)>$")
        set(item "${CMAKE_MATCH_2}")
    endwhile()
    set(${output} "${item}" PARENT_SCOPE)
endfunction()

# Sets `output` to TRUE when the links in `items` reach `runtime`, directly
# or through the interface links of the targets they name.
function(_gui_forms_trace_reaches items runtime output)
    set(pending ${items})
    set(seen "")
    while(pending)
        list(POP_FRONT pending item)
        _gui_forms_trace_link_item("${item}" item)
        if(item STREQUAL "" OR item MATCHES "^::@" OR NOT TARGET "${item}" OR item IN_LIST seen)
            continue()
        endif()
        list(APPEND seen "${item}")
        get_target_property(aliased "${item}" ALIASED_TARGET)
        if(aliased)
            set(item ${aliased})
        endif()
        if(item STREQUAL runtime)
            set(${output} TRUE PARENT_SCOPE)
            return()
        endif()
        get_target_property(interface "${item}" INTERFACE_LINK_LIBRARIES)
        if(interface)
            list(APPEND pending ${interface})
        endif()
    endwhile()
    set(${output} FALSE PARENT_SCOPE)
endfunction()

# Sets `output` to TRUE when a built target compiles some source with
# -fstx-trace: by its own options, by a source file's, or through the
# objects of a traced object library it takes in.
function(_gui_forms_trace_compiled_traced target output)
    get_target_property(type ${target} TYPE)
    if(NOT type MATCHES "^(STATIC_LIBRARY|SHARED_LIBRARY|MODULE_LIBRARY|EXECUTABLE|OBJECT_LIBRARY)$")
        set(${output} FALSE PARENT_SCOPE)
        return()
    endif()
    get_target_property(options ${target} COMPILE_OPTIONS)
    get_target_property(flags ${target} COMPILE_FLAGS)
    if("${options};${flags}" MATCHES "-fstx-trace")
        set(${output} TRUE PARENT_SCOPE)
        return()
    endif()
    get_target_property(sources ${target} SOURCES)
    if(NOT sources)
        set(sources "")
    endif()
    get_target_property(source_dir ${target} SOURCE_DIR)
    get_target_property(binary_dir ${target} BINARY_DIR)
    if(GUI_FORMS_TRACE_GUARD_DEBUG)
        get_target_property(debug_type ${target} TYPE)
        message(STATUS "function trace guard debug: ${target} (${debug_type}) SOURCES '${sources}' "
                       "SOURCE_DIR '${source_dir}' BINARY_DIR '${binary_dir}'")
    endif()
    foreach(source IN LISTS sources)
        if(source MATCHES "^\\$<TARGET_OBJECTS:([^>]+)>$")
            if(TARGET "${CMAKE_MATCH_1}")
                _gui_forms_trace_compiled_traced("${CMAKE_MATCH_1}" objects_traced)
                if(objects_traced)
                    set(${output} TRUE PARENT_SCOPE)
                    return()
                endif()
            endif()
            continue()
        endif()
        if(source MATCHES "\\$<")
            continue()
        endif()
        # The source file is looked up under every name it can have: as a path in the target's
        # source directory and in its binary directory (CMake places a relative, GENERATED source
        # in the binary directory, so a source-directory path alone can name a different source
        # file, which holds none of the target's properties), and as SOURCES spells it, where
        # that spelling means the same file from here (the target is this directory's).
        cmake_path(ABSOLUTE_PATH source BASE_DIRECTORY "${source_dir}" OUTPUT_VARIABLE in_source)
        cmake_path(ABSOLUTE_PATH source BASE_DIRECTORY "${binary_dir}" OUTPUT_VARIABLE in_binary)
        set(names "${in_source}" "${in_binary}")
        if(source_dir STREQUAL CMAKE_CURRENT_SOURCE_DIR)
            list(APPEND names "${source}")
        endif()
        list(REMOVE_DUPLICATES names)
        foreach(name IN LISTS names)
            get_property(source_options SOURCE "${name}" TARGET_DIRECTORY ${target} PROPERTY COMPILE_OPTIONS)
            get_property(source_flags SOURCE "${name}" TARGET_DIRECTORY ${target} PROPERTY COMPILE_FLAGS)
            if(GUI_FORMS_TRACE_GUARD_DEBUG)
                message(STATUS "function trace guard debug: ${target} source '${name}': "
                               "COMPILE_OPTIONS '${source_options}' COMPILE_FLAGS '${source_flags}'")
            endif()
            if("${source_options};${source_flags}" MATCHES "-fstx-trace")
                set(${output} TRUE PARENT_SCOPE)
                return()
            endif()
        endforeach()
    endforeach()
    set(${output} FALSE PARENT_SCOPE)
endfunction()

# gui_forms_check_function_trace(<directory>)
#
# Stops the configure when something is compiled with -fstx-trace without
# the trace runtime, in `directory` and the directories below it:
# - a CMAKE_<LANG>_FLAGS variable or a directory's compile options that name
#   -fstx-trace (they reach targets by scope, and through the test cache);
# - a built target compiled with -fstx-trace (its options, a source's, or a
#   traced object library's objects) whose links do not reach the runtime,
#   or, for a static or object library, whose interface links do not (its
#   users link its traced objects);
# - a target, imported ones included, that hands -fstx-trace to its users
#   (INTERFACE_COMPILE_OPTIONS) without handing them the runtime;
# - any -fstx-trace at all when STXlib's boundary holds no runtime.
# Each of these is a flag that is there: with tracing off (no runtime, or
# GUI_FORMS_FUNCTION_TRACE OFF) a tree that names no -fstx-trace passes.
#
# Imported targets compile nothing; they matter in two ways. As links that
# carry the runtime, they are followed from each traced target that links
# them, and a link the guard cannot see counts as not reaching the runtime,
# so a traced target is refused rather than passed. As carriers of the flag
# (INTERFACE_COMPILE_OPTIONS), the visible ones are read here. An imported
# target a subdirectory imports without GLOBAL cannot be read from here.
# Such a target comes from a package's config file: ours (stx's, GUI.Forms')
# export targets this guard read in the tree that built them, and
# -fstx-trace is our compiler's own flag, which no other package names. So
# the unseen ones are counted in the status line and not read.
function(gui_forms_check_function_trace directory)
    gui_forms_function_trace_runtime(runtime)
    set(problems "")
    foreach(language IN ITEMS C CXX OBJC OBJCXX)
        foreach(suffix IN ITEMS "" _DEBUG _RELEASE _RELWITHDEBINFO _MINSIZEREL)
            if("${CMAKE_${language}_FLAGS${suffix}}" MATCHES "-fstx-trace")
                list(APPEND problems "CMAKE_${language}_FLAGS${suffix} names -fstx-trace; it reaches every target, "
                                     "and the runtime reaches none of them")
            endif()
        endforeach()
    endforeach()
    _gui_forms_trace_directories("${directory}" directories)
    foreach(scope IN LISTS directories)
        get_property(scope_options DIRECTORY "${scope}" PROPERTY COMPILE_OPTIONS)
        if("${scope_options}" MATCHES "-fstx-trace")
            list(APPEND problems "the directory ${scope} compiles with -fstx-trace (add_compile_options); it "
                                 "reaches every target the directory defines, and through the test cache every "
                                 "test program, without the runtime (use gui_forms_trace_targets)")
        endif()
    endforeach()
    gui_forms_directory_targets("${directory}" targets)
    foreach(target IN LISTS targets)
        if(target STREQUAL runtime)
            continue()
        endif()
        _gui_forms_trace_compiled_traced(${target} traced)
        if(NOT traced)
            continue()
        endif()
        if(runtime STREQUAL "")
            list(APPEND problems "${target} is compiled with -fstx-trace, and STXlib's boundary holds no trace runtime")
            continue()
        endif()
        get_target_property(links ${target} LINK_LIBRARIES)
        _gui_forms_trace_reaches("${links}" ${runtime} reaches)
        if(NOT reaches)
            list(APPEND problems "${target} is compiled with -fstx-trace and does not link ${runtime}, "
                                 "which holds the trace runtime")
            continue()
        endif()
        get_target_property(type ${target} TYPE)
        if(type MATCHES "^(STATIC_LIBRARY|OBJECT_LIBRARY)$")
            get_target_property(interface ${target} INTERFACE_LINK_LIBRARIES)
            _gui_forms_trace_reaches("${interface}" ${runtime} hands_on)
            if(NOT hands_on)
                list(APPEND problems "${target} is compiled with -fstx-trace and does not hand ${runtime} to "
                                     "what links it (INTERFACE_LINK_LIBRARIES)")
            endif()
        endif()
    endforeach()
    _gui_forms_trace_imported_targets("${directory}" imported unseen)
    list(LENGTH imported imported_count)
    list(LENGTH unseen unseen_count)
    message(STATUS "GUI.Forms function trace guard in ${directory}: ${imported_count} imported targets read, "
                   "${unseen_count} imported in a subdirectory and not visible here (checked where exported)")
    foreach(target IN LISTS targets imported)
        get_target_property(interface_options ${target} INTERFACE_COMPILE_OPTIONS)
        if(NOT "${interface_options}" MATCHES "-fstx-trace")
            continue()
        endif()
        set(hands_on FALSE)
        if(NOT runtime STREQUAL "")
            _gui_forms_trace_reaches("${target}" ${runtime} hands_on)
        endif()
        if(NOT hands_on)
            list(APPEND problems "${target} hands -fstx-trace to what links it (INTERFACE_COMPILE_OPTIONS) "
                                 "without the trace runtime")
        endif()
    endforeach()
    if(problems)
        list(JOIN problems "\n  " text)
        # The first words are the refusal's marker (gui_forms_tests' function_trace_guard/run.cmake);
        # no status line of the guard contains "refused".
        message(FATAL_ERROR "GUI.Forms function trace guard refused this configure (cmake/FunctionTrace.cmake): "
                            "code compiled with -fstx-trace must link the trace runtime:\n  ${text}")
    endif()
endfunction()
