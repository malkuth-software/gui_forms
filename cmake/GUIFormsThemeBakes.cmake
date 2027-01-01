# Theme bakes a program carries (owner ruling 2026-12-06: a build does not
# include theme bakes the program is provably unable to use; a program that
# ships dynamic window generation includes all and does not attempt to
# sparse them). The bakes are the bundled theme images
# (assets/theme_bundles, `url("bundle:<stem>")`) and the shipped light-plane
# stores (assets/light_planes, the light-map primitive's `bake: <stem>`),
# about 6.8 MB of a program's data. src/core/resources/theme_bakes/
# theme_bakes.hpp describes how a program links them and the run-time half
# of the proof.
#
#   gui_forms_theme_bakes(<target> THEMES <id>... [BAKES <stem>...] [FIXED_THEME])
#   gui_forms_theme_bakes(<target> DYNAMIC_WINDOWS)
#   gui_forms_add_inline_styles(<target> NAMESPACE <c++ namespace> [THEME <id>] [MODE depth|color]
#                               STYLES <name> <control id> <css file> [<name> <control id> <css file>]...)
#
# THEMES declares the program's windows fixed at build time and names every
# built-in theme it can reach (the ThemeBase it compiles on, and any
# built-in theme it builds or offers the user): the C++ themes (gui-forms,
# classic, modern-flat, xp-style, windows7-style, macos-style,
# windows-professional, glossy-messenger) and the id of any
# package folder in assets/themes. The
# program's own theme packages (gui_forms_add_theme on the target or on a
# library it links, with their LIBRARY packages) are read without being
# named. BAKES names
# bakes the program reaches from code, as a bundle stem (window-light,
# colour-splash) or a light-map bake's stem (key, bezel, candy, slot,
# dialog_ok, dialog_cancel, indicator_backed, indicator_clear): an LCD
# instrument draws window-light, for one.
#
# The program then carries the closure of what those sheets name, and no
# other bake. A program that offers the whole registry (built_in_themes())
# reaches every built-in theme, so it carries what every one of them names,
# derived from its sources without a declaration. At the end of the calling directory the build reads the
# program's own sources (the target's and those of every library it links
# that is not GUI.Forms') and refuses, with the file named:
#   - a theme they name (FamiliarTheme::<id>, ThemeBase::<id>,
#     familiar_theme_named("<id>"), built_in_theme("<id>"),
#     built_in_theme_named("<id>")) that THEMES does not declare;
#   - a bundle they name ("bundle:<stem>") that the program does not carry;
#   - dynamic window generation (load_form_document_window), which a fixed
#     declaration cannot prove: such a program declares DYNAMIC_WINDOWS.
# It also refuses a C++ built-in theme that names a bake (so a declared C++
# theme provably reaches none), an unknown theme id or bake stem, a second
# declaration for one target, and DYNAMIC_WINDOWS with THEMES or BAKES.
#
# FIXED_THEME (an opt-in; owner ruling 2026-12-25) leaves the theme compiler
# out of the program. Each package theme THEMES names is compiled at build
# time by GUIForms::theme_check --bake (in GUI.Theme's Color mode too, where
# the program's sources name GuiThemeMode::color) and carried as a theme
# bake, which the program loads with no theme language
# (src/core/theme/theme_bake/theme_bake.hpp); the program's bakes source
# names no compiler entry (theme_bakes.hpp, ProgramThemeBakes::compiler), so
# the linker drops the compiler. A baked theme keeps the accent it was
# baked at and does not follow the host's. The build refuses, with the file
# named, sources that:
#   - compile a theme at run time (compile_theme_package(s),
#     compile_user_theme, compile_installed_theme, validate_theme_packages,
#     set_theme_sheet, set_theme_overrides);
#   - set an inline style from text in place (set_inline_style("...")):
#     a program bakes its inline styles with gui_forms_add_inline_styles;
#   - make a theme follow the host's accent (follows_host = true);
# and a C++ theme in THEMES (only packages bake) and FIXED_THEME without
# THEMES. The program's own theme packages (gui_forms_add_theme) are baked
# too when they name their BASE: compiled onto it with their CONTROLS by
# theme_check --bake, carried under "package:<name>" and read with
# gui_forms::read_program_theme_bake; a package without BASE, which the
# program would compile at run time, refuses. What the scan cannot
# see (text from a variable, a user theme named on the command line)
# compiles nothing at run time: the call refuses with E990
# theme_compiler_left_out, naming the declaration.
#
# gui_forms_add_inline_styles bakes a program's inline styles: each STYLES
# triple's CSS file is compiled for the stock control type named (its
# control id, text_box), against the built-in theme THEME (gui-theme unless
# named) in MODE (depth unless color), by theme_check --bake --inline-style,
# into a generated function <namespace>::<name>() returning a
# gui_forms::CompiledInlineStyle, declared in <namespace>_inline_styles.hpp
# (the namespace with "::" as "_": site::styles gives site_styles_inline_styles.hpp)
# (on the target's include path). Control::set_inline_style takes it with
# no theme compiler at run time, so a FIXED_THEME program keeps its inline
# styles; any program may use it, sparing the compile at run time.
#
# DYNAMIC_WINDOWS, like no declaration at all, keeps every bake: the
# program takes program_theme_bakes from the archive gui_forms_theme_bakes_all.
# The Gallery and Pocket Reference make windows from form documents at run
# time and so carry all. An installed SDK carries all as well (its
# dependency archive holds gui_forms_theme_bakes_all).
include_guard(GLOBAL)

# The shipped bakes: every bundled image file (its name, then "@<n>x" for
# its density) and every light-plane store, in the order they are packed.
# window-light is the photonic engine's reflected window light
# (theme-perception study, 2026-11-29), in six variants (the same window and
# walls, their ripples' seeds shifted) so that each well draws its own
# (tools/extract_window_light.py); colour-splash is candidate 1's sprayed
# flow, baked stronger in six variants (tools/bake_colour_splash.py); no
# stock theme names it. The stores are the dialog keys at 240
# pixels and the indicator jewels at 112 (the target gui_forms_light_planes
# makes them again).
function(_gui_forms_theme_bake_catalogue images_var stores_var)
    set(${images_var}
        window-light-0@2x window-light-1@2x window-light-2@2x window-light-3@2x window-light-4@2x window-light-5@2x
        colour-splash-0@2x colour-splash-1@2x colour-splash-2@2x colour-splash-3@2x colour-splash-4@2x
        colour-splash-5@2x
        PARENT_SCOPE)
    set(${stores_var}
        dialog_ok_up dialog_ok_down dialog_cancel_up dialog_cancel_down indicator_backed_up indicator_clear_up
        key_up key_down bezel_up candy_up candy_down slot_up
        PARENT_SCOPE)
endfunction()

# The built-in themes: those that are packages (every assets/themes/<id>
# holding a theme.json, the folders CMakeLists.txt's GUI_FORMS_THEME_PACKAGES
# collects and embeds) and those written in C++ (src/core/theme), which name
# no bake (checked below).
file(GLOB _gui_forms_package_manifests CONFIGURE_DEPENDS ${CMAKE_CURRENT_LIST_DIR}/../assets/themes/*/theme.json)
set(_GUI_FORMS_PACKAGE_THEMES)
foreach(_gui_forms_manifest IN LISTS _gui_forms_package_manifests)
    get_filename_component(_gui_forms_package_directory ${_gui_forms_manifest} DIRECTORY)
    get_filename_component(_gui_forms_package_theme ${_gui_forms_package_directory} NAME)
    list(APPEND _GUI_FORMS_PACKAGE_THEMES ${_gui_forms_package_theme})
endforeach()
list(SORT _GUI_FORMS_PACKAGE_THEMES)
# The C++ themes include the compatibility base gui-forms. Each
# file under src/core/theme/built_in_themes is named for
# the theme it registers (CMakeLists.txt's GUI_FORMS_CODE_THEME_SOURCES).
file(GLOB _gui_forms_code_theme_sources CONFIGURE_DEPENDS
     ${CMAKE_CURRENT_LIST_DIR}/../src/core/theme/built_in_themes/*.cpp)
set(_GUI_FORMS_CPP_THEMES)
foreach(_gui_forms_code_theme_source IN LISTS _gui_forms_code_theme_sources)
    get_filename_component(_gui_forms_code_theme ${_gui_forms_code_theme_source} NAME_WE)
    list(APPEND _GUI_FORMS_CPP_THEMES ${_gui_forms_code_theme})
endforeach()
set_property(GLOBAL PROPERTY GUI_FORMS_PACKAGE_THEMES ${_GUI_FORMS_PACKAGE_THEMES})
set_property(GLOBAL PROPERTY GUI_FORMS_CPP_THEMES ${_GUI_FORMS_CPP_THEMES})

# The image files of bundle `name` (a stem, or one variant's name, which
# draws every variant of its stem as the theme engine does).
function(_gui_forms_theme_bake_images_of name result)
    _gui_forms_theme_bake_catalogue(all_images all_stores)
    string(REGEX REPLACE "-[0-9]+$" "" stem "${name}")
    set(files "")
    foreach(file IN LISTS all_images)
        string(REGEX REPLACE "@[1-8]x$" "" file_name "${file}")
        string(REGEX REPLACE "-[0-9]+$" "" file_stem "${file_name}")
        if(file_name STREQUAL name OR file_stem STREQUAL stem)
            list(APPEND files "${file}")
        endif()
    endforeach()
    set(${result} "${files}" PARENT_SCOPE)
endfunction()

# The stores of light-map bake `stem` (its up store, and its down store
# where it presses).
function(_gui_forms_theme_bake_stores_of stem result)
    _gui_forms_theme_bake_catalogue(all_images all_stores)
    set(stores "")
    foreach(suffix IN ITEMS _up _down)
        if("${stem}${suffix}" IN_LIST all_stores)
            list(APPEND stores "${stem}${suffix}")
        endif()
    endforeach()
    set(${result} "${stores}" PARENT_SCOPE)
endfunction()

# What `sheets` (ARGN) reach: every image of each `bundle:<stem>` they
# name, the stores of each `bake: <stem>`, and the light-map primitive's
# default bake (dialog_ok, its choice 0) wherever they use the primitive,
# since a cascade may leave a part's bake unset. A name no bake has is left
# to the theme compile, which reports it (E413 for a bundle).
function(_gui_forms_theme_bake_sheet_reach images_var stores_var)
    set(images "")
    set(stems "")
    foreach(sheet IN LISTS ARGN)
        file(READ "${sheet}" text)
        string(REGEX MATCHALL "bundle:[a-z0-9._-]+" found "${text}")
        foreach(match IN LISTS found)
            string(SUBSTRING "${match}" 7 -1 name)
            _gui_forms_theme_bake_images_of("${name}" files)
            list(APPEND images ${files})
        endforeach()
        if(text MATCHES "primitive:[ \t\r\n]*light-map")
            list(APPEND stems dialog_ok)
        endif()
        string(REGEX MATCHALL "bake:[ \t\r\n]*[a-z_]+" found "${text}")
        foreach(match IN LISTS found)
            string(REGEX REPLACE "^bake:[ \t\r\n]*" "" stem "${match}")
            list(APPEND stems "${stem}")
        endforeach()
    endforeach()
    set(stores "")
    foreach(stem IN LISTS stems)
        _gui_forms_theme_bake_stores_of("${stem}" found)
        list(APPEND stores ${found})
    endforeach()
    set(${images_var} "${images}" PARENT_SCOPE)
    set(${stores_var} "${stores}" PARENT_SCOPE)
endfunction()

# The source generating program_theme_bakes into `output`, packing `images`
# and `stores` and naming the rest of the catalogue left out.
# Optional after `stores`: whether the program keeps the theme compiler
# (default 1), then its baked themes as <key>=<file> entries (FIXED_THEME).
function(_gui_forms_theme_bakes_command output declaration fixed images stores)
    get_filename_component(root "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/.." ABSOLUTE)
    set(compiler 1)
    if(ARGC GREATER 5)
        set(compiler "${ARGV5}")
    endif()
    set(theme_bakes "")
    set(theme_bake_files "")
    if(ARGC GREATER 6)
        set(theme_bakes "${ARGV6}")
        foreach(entry IN LISTS theme_bakes)
            string(REGEX REPLACE "^[^=]+=" "" file "${entry}")
            list(APPEND theme_bake_files "${file}")
        endforeach()
    endif()
    _gui_forms_theme_bake_catalogue(all_images all_stores)
    # The catalogue's order, each once.
    set(packed_images "")
    set(left_out "")
    foreach(file IN LISTS all_images)
        string(REGEX REPLACE "@[1-8]x$" "" name "${file}")
        string(REGEX REPLACE "-[0-9]+$" "" stem "${name}")
        if(file IN_LIST images)
            list(APPEND packed_images "${file}")
        elseif(NOT stem IN_LIST left_out)
            list(APPEND left_out "${stem}")
        endif()
    endforeach()
    set(packed_stores "")
    set(store_stems "")
    foreach(store IN LISTS all_stores)
        string(REGEX REPLACE "_(up|down)$" "" stem "${store}")
        if(store IN_LIST stores)
            list(APPEND packed_stores "${store}")
            list(APPEND store_stems "${stem}")
        endif()
    endforeach()
    foreach(store IN LISTS all_stores)
        string(REGEX REPLACE "_(up|down)$" "" stem "${store}")
        if(NOT stem IN_LIST store_stems AND NOT stem IN_LIST left_out)
            list(APPEND left_out "${stem}")
        endif()
    endforeach()
    set(depends "")
    foreach(file IN LISTS packed_images)
        list(APPEND depends "${root}/assets/theme_bundles/${file}.png")
    endforeach()
    foreach(store IN LISTS packed_stores)
        list(APPEND depends "${root}/assets/light_planes/${store}.gflp")
    endforeach()
    # Lists cross the command line joined by '|', which no name holds.
    string(REPLACE ";" "|" images_argument "${packed_images}")
    string(REPLACE ";" "|" stores_argument "${packed_stores}")
    string(REPLACE ";" "|" left_out_argument "${left_out}")
    string(REPLACE ";" "|" theme_bakes_argument "${theme_bakes}")
    get_filename_component(directory "${output}" DIRECTORY)
    set(script "${root}/cmake/embed_theme_bakes.cmake")
    add_custom_command(
        OUTPUT "${output}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${directory}"
        COMMAND "${CMAKE_COMMAND}" "-DHEADER=${root}/src/core/resources/theme_bakes/theme_bakes.hpp"
                "-DIMAGE_SOURCE=${root}/assets/theme_bundles" "-DIMAGES=${images_argument}"
                "-DSTORE_SOURCE=${root}/assets/light_planes" "-DSTORES=${stores_argument}"
                "-DLEFT_OUT=${left_out_argument}" "-DDECLARATION=${declaration}" "-DFIXED=${fixed}"
                "-DCOMPILER=${compiler}" "-DTHEME_BAKES=${theme_bakes_argument}"
                "-DOUTPUT=${output}" -P "${script}"
        DEPENDS ${depends} ${theme_bake_files} "${script}"
        COMMENT "Embedding the theme bakes: ${declaration}"
        VERBATIM)
    list(LENGTH packed_images image_count)
    list(LENGTH packed_stores store_count)
    string(REPLACE ";" " " left_out_text "${left_out}")
    if(left_out_text STREQUAL "")
        set(left_out_text "none")
    endif()
    message(STATUS "GUI.Forms theme bakes (${declaration}): ${image_count} images and ${store_count} stores packed; "
                   "left out: ${left_out_text}")
endfunction()

# Fails the configure if a C++ built-in theme's sources name a bake: the
# proof takes a declared C++ theme to reach none. Once a configure.
function(_gui_forms_theme_bakes_check_cpp_themes root)
    get_property(checked GLOBAL PROPERTY _GUI_FORMS_CPP_THEMES_CHECKED)
    if(checked)
        return()
    endif()
    set_property(GLOBAL PROPERTY _GUI_FORMS_CPP_THEMES_CHECKED ON)
    file(GLOB_RECURSE sources "${root}/src/core/theme/*.cpp" "${root}/src/core/theme/*.hpp")
    foreach(source IN LISTS sources)
        file(READ "${source}" text)
        if(text MATCHES "bundle:[a-z0-9]" OR text MATCHES "primitive:[ \t]*light-map")
            message(FATAL_ERROR "gui_forms_theme_bakes: the C++ theme source ${source} names a theme bake; make "
                                "the theme a package (assets/themes) or teach cmake/GUIFormsThemeBakes.cmake its bakes")
        endif()
    endforeach()
endfunction()

# The C and C++ sources of `target` and of every library it links that is
# defined outside GUI.Forms, and the theme package directories they record
# (gui_forms_add_theme).
function(_gui_forms_theme_bakes_program_sources target root sources_var packages_var)
    set(pending "${target}")
    set(visited "")
    set(sources "")
    set(packages "")
    while(pending)
        list(POP_FRONT pending current)
        if(current IN_LIST visited OR NOT TARGET "${current}")
            continue()
        endif()
        list(APPEND visited "${current}")
        get_target_property(aliased "${current}" ALIASED_TARGET)
        if(aliased)
            list(APPEND pending "${aliased}")
            continue()
        endif()
        get_target_property(imported "${current}" IMPORTED)
        get_target_property(directory "${current}" SOURCE_DIR)
        if(imported)
            continue()
        endif()
        cmake_path(IS_PREFIX root "${directory}" NORMALIZE inside_gui_forms)
        if(inside_gui_forms)
            continue()
        endif()
        get_target_property(recorded "${current}" GUI_FORMS_THEME_PACKAGE_DIRECTORIES)
        if(recorded)
            list(APPEND packages ${recorded})
        endif()
        get_target_property(type "${current}" TYPE)
        set(links "")
        if(NOT type STREQUAL "INTERFACE_LIBRARY")
            get_target_property(own "${current}" SOURCES)
            foreach(source IN LISTS own)
                if(source MATCHES "\\$<" OR NOT source MATCHES "\\.(c|cc|cpp|cxx|h|hh|hpp|hxx|m|mm|inc)$")
                    continue()
                endif()
                get_filename_component(absolute "${source}" ABSOLUTE BASE_DIR "${directory}")
                if(EXISTS "${absolute}")
                    list(APPEND sources "${absolute}")
                endif()
            endforeach()
            get_target_property(links "${current}" LINK_LIBRARIES)
        endif()
        get_target_property(interface_links "${current}" INTERFACE_LINK_LIBRARIES)
        foreach(link IN LISTS links interface_links)
            # $<LINK_ONLY:x> and $<BUILD_INTERFACE:x> name x; any other
            # expression is left unread.
            string(REGEX REPLACE "^\\$<(LINK_ONLY|BUILD_INTERFACE|BUILD_LOCAL_INTERFACE):([^>]+)>$" "\\2" link "${link}")
            if(link AND NOT link MATCHES "\\$<" AND TARGET "${link}")
                list(APPEND pending "${link}")
            endif()
        endforeach()
    endwhile()
    list(REMOVE_DUPLICATES sources)
    list(REMOVE_DUPLICATES packages)
    set(${sources_var} "${sources}" PARENT_SCOPE)
    set(${packages_var} "${packages}" PARENT_SCOPE)
endfunction()

# A theme id as code spells it (FamiliarTheme::modern_flat) made the id
# (modern-flat).
function(_gui_forms_theme_bakes_theme_id spelling result)
    string(REPLACE "_" "-" id "${spelling}")
    set(${result} "${id}" PARENT_SCOPE)
endfunction()

# Runs at the end of the calling directory, once every source and library
# of the target is known.
# The theme check a build-time compile runs: the host's in a cross build
# (cmake/HostTools.cmake).
function(_gui_forms_theme_bakes_theme_check result caller)
    set(theme_check GUIForms::theme_check)
    if(COMMAND gui_forms_host_tool_for)
        gui_forms_host_tool_for(theme_check GUIForms::theme_check)
    endif()
    if(NOT TARGET ${theme_check})
        message(FATAL_ERROR "${caller}: GUIForms::theme_check is not available (build or install GUI.Forms with "
                            "GUI_FORMS_BUILD_FORM_COMPILER), and it compiles the theme at build time")
    endif()
    set(${result} "${theme_check}" PARENT_SCOPE)
endfunction()

# FIXED_THEME's proof over the program's own `sources` (the header comment
# lists what it refuses).
function(_gui_forms_theme_bakes_fixed_theme_proof target sources packages themes)
    foreach(package IN LISTS packages)
        get_property(base GLOBAL PROPERTY "GUI_FORMS_THEME_PACKAGE_BASE:${package}")
        if(NOT base)
            message(FATAL_ERROR "gui_forms_theme_bakes(${target}): FIXED_THEME carries no theme compiler, but the "
                                "program compiles its theme package ${package} at run time (gui_forms_add_theme "
                                "without BASE); name its BASE so that it is baked")
        endif()
    endforeach()
    get_property(package_themes GLOBAL PROPERTY GUI_FORMS_PACKAGE_THEMES)
    foreach(id IN LISTS themes)
        if(NOT id IN_LIST package_themes)
            message(FATAL_ERROR "gui_forms_theme_bakes(${target}): FIXED_THEME bakes package themes only, and "
                                "${id} is a C++ theme compiled at first use")
        endif()
    endforeach()
    set(refused
        "compile_theme_package[s]?\\(" "compile_user_theme\\(" "compile_installed_theme\\("
        "validate_theme_packages\\(" "set_theme_sheet\\(" "set_theme_overrides\\("
        "set_inline_style\\([ \t\r\n]*\"" "follows_host[ \t]*=[ \t]*true")
    foreach(source IN LISTS sources)
        file(READ "${source}" text)
        foreach(pattern IN LISTS refused)
            string(REGEX MATCH "${pattern}" found "${text}")
            if(found)
                message(FATAL_ERROR "gui_forms_theme_bakes(${target}): ${source} needs the theme compiler at run "
                                    "time (${found}), which FIXED_THEME leaves out; bake inline styles with "
                                    "gui_forms_add_inline_styles, or drop FIXED_THEME")
            endif()
        endforeach()
    endforeach()
endfunction()

# The bakes of the FIXED_THEME program's `themes`, as <key>=<file> entries,
# each made by a build-time command: GUI.Theme in Color mode too where
# `sources` name GuiThemeMode::color.
function(_gui_forms_theme_bakes_theme_commands target sources themes result)
    get_filename_component(root "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/.." ABSOLUTE)
    _gui_forms_theme_bakes_theme_check(theme_check "gui_forms_theme_bakes(${target}) FIXED_THEME")
    set(color OFF)
    foreach(source IN LISTS sources)
        file(READ "${source}" text)
        if(text MATCHES "GuiThemeMode::color")
            set(color ON)
            break()
        endif()
    endforeach()
    set(directory "${CMAKE_CURRENT_BINARY_DIR}/gui_forms_theme_bakes/${target}")
    set(entries "")
    foreach(id IN LISTS themes)
        set(modes depth)
        if(id STREQUAL "gui-theme" AND color)
            list(APPEND modes color)
        endif()
        file(GLOB sheets "${root}/assets/themes/${id}/*")
        foreach(mode IN LISTS modes)
            set(key "${id}")
            set(leaf "${id}")
            if(mode STREQUAL "color")
                set(key "${id}/color")
                set(leaf "${id}-color")
            endif()
            set(file "${directory}/${leaf}.gftb")
            add_custom_command(
                OUTPUT "${file}"
                COMMAND "${CMAKE_COMMAND}" -E make_directory "${directory}"
                COMMAND ${theme_check} --bake "${file}" --familiar "${id}" --mode "${mode}"
                DEPENDS ${sheets} "$<TARGET_FILE:${theme_check}>"
                COMMENT "Compiling the theme ${key} for ${target} (FIXED_THEME)"
                VERBATIM)
            list(APPEND entries "${key}=${file}")
        endforeach()
    endforeach()
    set(${result} "${entries}" PARENT_SCOPE)
endfunction()

# The bakes of the FIXED_THEME program's own packages (gui_forms_add_theme
# BASE), as <key>=<file> entries: each compiled onto its base with its
# control declarations, keyed by its name (theme.json "name").
function(_gui_forms_theme_bakes_package_commands target packages result)
    _gui_forms_theme_bakes_theme_check(theme_check "gui_forms_theme_bakes(${target}) FIXED_THEME")
    set(directory "${CMAKE_CURRENT_BINARY_DIR}/gui_forms_theme_bakes/${target}")
    set(entries "")
    foreach(package IN LISTS packages)
        get_property(base GLOBAL PROPERTY "GUI_FORMS_THEME_PACKAGE_BASE:${package}")
        get_property(controls GLOBAL PROPERTY "GUI_FORMS_THEME_PACKAGE_CONTROLS:${package}")
        get_property(mode GLOBAL PROPERTY "GUI_FORMS_THEME_PACKAGE_MODE:${package}")
        if(NOT mode)
            set(mode depth)
        endif()
        file(READ "${package}/theme.json" manifest)
        string(JSON name ERROR_VARIABLE invalid GET "${manifest}" name)
        if(invalid OR NOT name MATCHES "^[a-z0-9][a-z0-9._-]*$")
            message(FATAL_ERROR "gui_forms_theme_bakes(${target}): ${package}/theme.json names no package name "
                                "a bake can be keyed by")
        endif()
        set(controls_arguments "")
        foreach(file IN LISTS controls)
            list(APPEND controls_arguments --controls "${file}")
        endforeach()
        file(GLOB package_files "${package}/*")
        set(file "${directory}/package-${name}.gftb")
        add_custom_command(
            OUTPUT "${file}"
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${directory}"
            COMMAND ${theme_check} --bake "${file}" --base "${base}" --mode "${mode}" ${controls_arguments} "${package}"
            DEPENDS ${package_files} ${controls} "$<TARGET_FILE:${theme_check}>"
            COMMENT "Compiling the theme package ${name} onto ${base} (${mode}) for ${target} (FIXED_THEME)"
            VERBATIM)
        list(APPEND entries "package:${name}=${file}")
    endforeach()
    set(${result} "${entries}" PARENT_SCOPE)
endfunction()

function(_gui_forms_theme_bakes_resolve target themes bakes fixed_theme)
    get_filename_component(root "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/.." ABSOLUTE)
    get_property(package_themes GLOBAL PROPERTY GUI_FORMS_PACKAGE_THEMES)
    _gui_forms_theme_bakes_check_cpp_themes("${root}")
    _gui_forms_theme_bakes_program_sources("${target}" "${root}" sources packages)
    # The program's own code: the themes, bundles and run-time windows it names.
    set(code_bundles "")
    # The whole registry (built_in_themes()) reaches every built-in theme:
    # the program carries what every one of them names, derived here before
    # the names are checked, as if THEMES named them all.
    foreach(source IN LISTS sources)
        file(READ "${source}" text)
        if(text MATCHES "built_in_themes\\(\\)")
            get_property(cpp_themes GLOBAL PROPERTY GUI_FORMS_CPP_THEMES)
            list(APPEND themes ${cpp_themes} ${package_themes})
            list(REMOVE_DUPLICATES themes)
            break()
        endif()
    endforeach()
    foreach(source IN LISTS sources)
        file(READ "${source}" text)
        if(text MATCHES "load_form_document_window")
            message(FATAL_ERROR "gui_forms_theme_bakes(${target}): ${source} makes windows from form documents at "
                                "run time (load_form_document_window), which a fixed THEMES declaration cannot prove; "
                                "declare DYNAMIC_WINDOWS, which carries every bake")
        endif()
        string(REGEX MATCHALL "(FamiliarTheme|ThemeBase)::[a-z0-9_]+" found "${text}")
        string(REGEX MATCHALL "(familiar_theme_named|built_in_theme_named|built_in_theme)\\(\"[a-z0-9-]+\"" named
                     "${text}")
        foreach(match IN LISTS found named)
            string(REGEX REPLACE "^(FamiliarTheme|ThemeBase)::|^(familiar_theme_named|built_in_theme_named|built_in_theme)\\(\"|\"$"
                   "" spelling "${match}")
            _gui_forms_theme_bakes_theme_id("${spelling}" id)
            if(id STREQUAL "count")
                continue()
            endif()
            if(NOT id IN_LIST themes)
                message(FATAL_ERROR "gui_forms_theme_bakes(${target}): ${source} reaches the theme ${id} "
                                    "(${match}), which THEMES does not declare")
            endif()
        endforeach()
        string(REGEX MATCHALL "\"bundle:[a-z0-9._-]+" found "${text}")
        foreach(match IN LISTS found)
            string(SUBSTRING "${match}" 8 -1 name)
            list(APPEND code_bundles "${name}|${source}")
        endforeach()
    endforeach()
    # The sheets the declared themes and the program's packages hold.
    set(sheets "")
    foreach(id IN LISTS themes)
        if(id STREQUAL "candy")
            file(GLOB legacy_sheets "${root}/assets/compatibility/candy/*.css")
            list(APPEND sheets ${legacy_sheets})
        endif()
        if(id IN_LIST package_themes)
            file(GLOB theme_sheets "${root}/assets/themes/${id}/*.css")
            list(APPEND sheets ${theme_sheets})
        endif()
    endforeach()
    foreach(package IN LISTS packages)
        file(GLOB package_sheets "${package}/*.css")
        list(APPEND sheets ${package_sheets})
    endforeach()
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${sheets})
    _gui_forms_theme_bake_sheet_reach(images stores ${sheets})
    foreach(name IN LISTS bakes)
        _gui_forms_theme_bake_images_of("${name}" named_images)
        _gui_forms_theme_bake_stores_of("${name}" named_stores)
        if(NOT named_images AND NOT named_stores)
            message(FATAL_ERROR "gui_forms_theme_bakes(${target}): BAKES names ${name}, which is no shipped bake")
        endif()
        list(APPEND images ${named_images})
        list(APPEND stores ${named_stores})
    endforeach()
    foreach(entry IN LISTS code_bundles)
        string(REPLACE "|" ";" parts "${entry}")
        list(GET parts 0 name)
        list(GET parts 1 source)
        _gui_forms_theme_bake_images_of("${name}" named_images)
        foreach(file IN LISTS named_images)
            if(NOT file IN_LIST images)
                message(FATAL_ERROR "gui_forms_theme_bakes(${target}): ${source} names bundle:${name}, which the "
                                    "declared themes do not reach; name it in BAKES")
            endif()
        endforeach()
    endforeach()
    string(REPLACE ";" " " themes_text "${themes}")
    set(declaration "${target}: gui_forms_theme_bakes THEMES ${themes_text}")
    if(bakes)
        string(REPLACE ";" " " bakes_text "${bakes}")
        string(APPEND declaration " BAKES ${bakes_text}")
    endif()
    set(compiler 1)
    set(theme_bakes "")
    if(fixed_theme)
        _gui_forms_theme_bakes_fixed_theme_proof("${target}" "${sources}" "${packages}" "${themes}")
        _gui_forms_theme_bakes_theme_commands("${target}" "${sources}" "${themes}" theme_bakes)
        _gui_forms_theme_bakes_package_commands("${target}" "${packages}" package_bakes)
        list(APPEND theme_bakes ${package_bakes})
        set(compiler 0)
        string(APPEND declaration " FIXED_THEME")
    endif()
    _gui_forms_theme_bakes_command("${CMAKE_CURRENT_BINARY_DIR}/gui_forms_theme_bakes/${target}.cpp"
                                   "${declaration}" 1 "${images}" "${stores}" ${compiler} "${theme_bakes}")
    target_sources("${target}" PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/gui_forms_theme_bakes/${target}.cpp")
endfunction()

function(gui_forms_theme_bakes target)
    cmake_parse_arguments(PARSE_ARGV 1 BAKES "DYNAMIC_WINDOWS;FIXED_THEME" "" "THEMES;BAKES")
    if(BAKES_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "gui_forms_theme_bakes: unknown arguments ${BAKES_UNPARSED_ARGUMENTS}")
    endif()
    if(NOT TARGET "${target}")
        message(FATAL_ERROR "gui_forms_theme_bakes: ${target} is not a target")
    endif()
    get_target_property(type "${target}" TYPE)
    if(NOT type STREQUAL "EXECUTABLE" AND NOT type STREQUAL "SHARED_LIBRARY" AND NOT type STREQUAL "MODULE_LIBRARY")
        message(FATAL_ERROR "gui_forms_theme_bakes: ${target} is not a program; declare on the executable (or the "
                            "module) that links GUI.Forms")
    endif()
    get_target_property(declared "${target}" GUI_FORMS_THEME_BAKES)
    if(declared)
        message(FATAL_ERROR "gui_forms_theme_bakes: ${target} is declared twice")
    endif()
    if(BAKES_FIXED_THEME AND NOT BAKES_THEMES)
        message(FATAL_ERROR "gui_forms_theme_bakes(${target}): FIXED_THEME bakes the themes THEMES declares; "
                            "declare them")
    endif()
    if(BAKES_DYNAMIC_WINDOWS)
        if(BAKES_THEMES OR BAKES_BAKES)
            message(FATAL_ERROR "gui_forms_theme_bakes(${target}): DYNAMIC_WINDOWS carries every bake and cannot be "
                                "combined with a fixed THEMES or BAKES set")
        endif()
        set_property(TARGET "${target}" PROPERTY GUI_FORMS_THEME_BAKES all)
        return()
    endif()
    if(NOT BAKES_THEMES)
        message(FATAL_ERROR "gui_forms_theme_bakes(${target}): declare THEMES (the windows are fixed at build time) "
                            "or DYNAMIC_WINDOWS")
    endif()
    get_property(package_themes GLOBAL PROPERTY GUI_FORMS_PACKAGE_THEMES)
    get_property(cpp_themes GLOBAL PROPERTY GUI_FORMS_CPP_THEMES)
    foreach(id IN LISTS BAKES_THEMES)
        # These two C++ builders predate the registry and keep their ids.
        if(id STREQUAL "candy" OR id STREQUAL "lodestone")
            continue()
        endif()
        if(NOT id IN_LIST package_themes AND NOT id IN_LIST cpp_themes)
            message(FATAL_ERROR "gui_forms_theme_bakes(${target}): THEMES names ${id}, which is no built-in theme")
        endif()
    endforeach()
    set_property(TARGET "${target}" PROPERTY GUI_FORMS_THEME_BAKES fixed)
    # At the end of this directory, when the target's sources and libraries
    # are all known. The values are written into the call, which is
    # evaluated then, in the directory's scope.
    cmake_language(EVAL CODE
        "cmake_language(DEFER CALL _gui_forms_theme_bakes_resolve [==[${target}]==] [==[${BAKES_THEMES}]==] [==[${BAKES_BAKES}]==] [==[${BAKES_FIXED_THEME}]==])")
endfunction()

function(gui_forms_add_inline_styles target)
    cmake_parse_arguments(PARSE_ARGV 1 STYLES "" "NAMESPACE;THEME;MODE" "STYLES")
    if(STYLES_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "gui_forms_add_inline_styles: unknown arguments ${STYLES_UNPARSED_ARGUMENTS}")
    endif()
    if(NOT TARGET "${target}")
        message(FATAL_ERROR "gui_forms_add_inline_styles: ${target} is not a target")
    endif()
    if(NOT STYLES_NAMESPACE MATCHES "^[A-Za-z_][A-Za-z0-9_]*(::[A-Za-z_][A-Za-z0-9_]*)*$")
        message(FATAL_ERROR "gui_forms_add_inline_styles(${target}): NAMESPACE names a C++ namespace")
    endif()
    if(NOT STYLES_THEME)
        set(STYLES_THEME gui-theme)
    endif()
    if(NOT STYLES_MODE)
        set(STYLES_MODE depth)
    endif()
    if(NOT STYLES_MODE MATCHES "^(depth|color)$")
        message(FATAL_ERROR "gui_forms_add_inline_styles(${target}): MODE is depth or color")
    endif()
    list(LENGTH STYLES_STYLES count)
    math(EXPR remainder "${count} % 3")
    if(count EQUAL 0 OR NOT remainder EQUAL 0)
        message(FATAL_ERROR "gui_forms_add_inline_styles(${target}): STYLES takes <name> <control id> <css file> "
                            "triples")
    endif()
    get_filename_component(root "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/.." ABSOLUTE)
    _gui_forms_theme_bakes_theme_check(theme_check "gui_forms_add_inline_styles(${target})")
    string(REPLACE "::" "_" stem "${STYLES_NAMESPACE}")
    set(directory "${CMAKE_CURRENT_BINARY_DIR}/gui_forms_inline_styles/${target}")
    file(GLOB sheets "${root}/assets/themes/${STYLES_THEME}/*")
    set(entries "")
    set(bakes "")
    set(declarations "")
    math(EXPR last "${count} - 1")
    foreach(index RANGE 0 ${last} 3)
        math(EXPR control_index "${index} + 1")
        math(EXPR file_index "${index} + 2")
        list(GET STYLES_STYLES ${index} name)
        list(GET STYLES_STYLES ${control_index} control)
        list(GET STYLES_STYLES ${file_index} css)
        if(NOT name MATCHES "^[a-z_][a-z0-9_]*$")
            message(FATAL_ERROR "gui_forms_add_inline_styles(${target}): ${name} is no function name")
        endif()
        get_filename_component(css "${css}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
        set(bake "${directory}/${name}.gfis")
        add_custom_command(
            OUTPUT "${bake}" "${bake}.bound"
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${directory}"
            COMMAND ${theme_check} --bake "${bake}" --familiar "${STYLES_THEME}" --mode "${STYLES_MODE}"
                    --inline-style "${css}" --control "${control}"
            DEPENDS "${css}" ${sheets} "$<TARGET_FILE:${theme_check}>"
            COMMENT "Compiling the inline style ${STYLES_NAMESPACE}::${name} for ${target}"
            VERBATIM)
        list(APPEND entries "${name}=${css}=${bake}")
        list(APPEND bakes "${bake}" "${bake}.bound")
        string(APPEND declarations
               "[[nodiscard]] const gui_forms::CompiledInlineStyle& ${name}() noexcept;\n")
    endforeach()
    # The header is known at configure time: the names, not the bytes.
    set(header "${directory}/${stem}_inline_styles.hpp")
    set(header_text "#pragma once\n// Generated by GUI.Forms' gui_forms_add_inline_styles; do not edit.\n")
    string(APPEND header_text "#include <gui_forms/theme/compiled_inline_style/compiled_inline_style.hpp>\n\n")
    string(APPEND header_text "namespace ${STYLES_NAMESPACE} {\n\n${declarations}\n} // namespace ${STYLES_NAMESPACE}\n")
    set(existing "")
    if(EXISTS "${header}")
        file(READ "${header}" existing)
    endif()
    if(NOT existing STREQUAL header_text)
        file(WRITE "${header}" "${header_text}")
    endif()
    set(source "${directory}/${stem}_inline_styles.cpp")
    string(REPLACE ";" "|" entries_argument "${entries}")
    add_custom_command(
        OUTPUT "${source}"
        COMMAND "${CMAKE_COMMAND}" "-DHEADER=${header}" "-DNAMESPACE=${STYLES_NAMESPACE}"
                "-DSTYLES=${entries_argument}" "-DOUTPUT=${source}" -P "${root}/cmake/embed_inline_styles.cmake"
        DEPENDS ${bakes} "${root}/cmake/embed_inline_styles.cmake"
        COMMENT "Embedding the inline styles of ${target}"
        VERBATIM)
    target_sources("${target}" PRIVATE "${source}")
    target_include_directories("${target}" PRIVATE "${directory}")
endfunction()
