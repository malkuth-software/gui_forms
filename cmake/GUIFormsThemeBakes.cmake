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
#   gui_forms_theme_bakes(<target> THEMES <id>... [BAKES <stem>...])
#   gui_forms_theme_bakes(<target> DYNAMIC_WINDOWS)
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
# flow, baked stronger in six variants (tools/bake_colour_splash.py),
# gui.material's shelves' splash. The stores are the dialog keys at 240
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
function(_gui_forms_theme_bakes_command output declaration fixed images stores)
    get_filename_component(root "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/.." ABSOLUTE)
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
    get_filename_component(directory "${output}" DIRECTORY)
    set(script "${root}/cmake/embed_theme_bakes.cmake")
    add_custom_command(
        OUTPUT "${output}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${directory}"
        COMMAND "${CMAKE_COMMAND}" "-DHEADER=${root}/src/core/resources/theme_bakes/theme_bakes.hpp"
                "-DIMAGE_SOURCE=${root}/assets/theme_bundles" "-DIMAGES=${images_argument}"
                "-DSTORE_SOURCE=${root}/assets/light_planes" "-DSTORES=${stores_argument}"
                "-DLEFT_OUT=${left_out_argument}" "-DDECLARATION=${declaration}" "-DFIXED=${fixed}"
                "-DOUTPUT=${output}" -P "${script}"
        DEPENDS ${depends} "${script}"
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
function(_gui_forms_theme_bakes_resolve target themes bakes)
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
    _gui_forms_theme_bakes_command("${CMAKE_CURRENT_BINARY_DIR}/gui_forms_theme_bakes/${target}.cpp"
                                   "${declaration}" 1 "${images}" "${stores}")
    target_sources("${target}" PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/gui_forms_theme_bakes/${target}.cpp")
endfunction()

function(gui_forms_theme_bakes target)
    cmake_parse_arguments(PARSE_ARGV 1 BAKES "DYNAMIC_WINDOWS" "" "THEMES;BAKES")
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
        "cmake_language(DEFER CALL _gui_forms_theme_bakes_resolve [==[${target}]==] [==[${BAKES_THEMES}]==] [==[${BAKES_BAKES}]==])")
endfunction()
