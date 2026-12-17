# Build-time embedding of the theme packages that ship with GUI.Forms
# (runtime themes, owner 2026-11-29: a theme that cannot be loaded at run
# time is a design fault, so the built-in themes are packages of files,
# loaded through the same path as any other):
#   cmake -DSOURCE=<assets/themes> -DTHEMES=<id|id|...> -DOUTPUT=<inc>
#         -P embed_theme_packages.cmake
# Each theme is a directory <SOURCE>/<id> holding theme.json and the files it
# names: floor.css, floor-dark.css (optional) and parts.css. Each file becomes
# one constexpr byte array, and the table theme_packages.cpp reads names its
# theme and path. A missing manifest, floor or parts sheet fails the build,
# not the program; the manifest's hashes are checked when the package is
# compiled, as any package's are. A second table registers each package
# (the built-in theme registry, familiar_themes.hpp's built_in_themes): its
# id, the manifest's `name`, which must be the directory's; its title, the
# manifest's `title` (the id where absent); and its order, the manifest's
# `order` (after every ordered theme where absent); and its accent, the
# manifest's `accent` (#rrggbb; none where absent).
cmake_minimum_required(VERSION 3.25)
string(REPLACE "|" ";" THEMES "${THEMES}")
set(arrays "")
set(entries "")
set(records "")
set(count 0)
set(package_count 0)
foreach(theme IN LISTS THEMES)
    if(NOT theme MATCHES "^[a-z0-9][a-z0-9-]*$")
        message(FATAL_ERROR "Theme package name is malformed: ${theme}")
    endif()
    set(manifest_path "${SOURCE}/${theme}/theme.json")
    if(NOT EXISTS "${manifest_path}")
        message(FATAL_ERROR "Theme package file is missing: ${manifest_path}")
    endif()
    file(READ "${manifest_path}" manifest)
    string(JSON name ERROR_VARIABLE problem GET "${manifest}" name)
    if(problem OR NOT name STREQUAL theme)
        message(FATAL_ERROR "Theme package ${manifest_path} must be named ${theme}, its directory")
    endif()
    string(JSON title ERROR_VARIABLE problem GET "${manifest}" title)
    if(problem)
        set(title "${theme}")
    endif()
    # The title is written into a C++ string literal: no quote, backslash or
    # line break.
    string(FIND "${title}" "\"" quote)
    string(FIND "${title}" "\\" backslash)
    string(FIND "${title}" "\n" line_break)
    if(title STREQUAL "" OR NOT quote EQUAL -1 OR NOT backslash EQUAL -1 OR NOT line_break EQUAL -1)
        message(FATAL_ERROR "Theme package ${manifest_path} has a title that cannot be embedded: ${title}")
    endif()
    string(JSON order ERROR_VARIABLE problem GET "${manifest}" order)
    set(ordered "true")
    if(problem)
        set(order 0)
        set(ordered "false")
    elseif(NOT order MATCHES "^(0|[1-9][0-9]?[0-9]?[0-9]?[0-9]?[0-9]?[0-9]?[0-9]?[0-9]?)$")
        message(FATAL_ERROR "Theme package ${manifest_path} has an order that is not a whole number below 10^9: ${order}")
    endif()
    string(JSON accent ERROR_VARIABLE problem GET "${manifest}" accent)
    set(has_accent "true")
    if(problem)
        set(accent "#000000")
        set(has_accent "false")
    elseif(NOT accent MATCHES "^#[0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f]$")
        message(FATAL_ERROR "Theme package ${manifest_path} has an accent that is not #rrggbb: ${accent}")
    endif()
    string(SUBSTRING "${accent}" 1 6 accent_hex)
    string(APPEND records
           "    EmbeddedThemePackage{\"${theme}\", \"${title}\", ${order}U, ${ordered}, 0x${accent_hex}U, ${has_accent}},\n")
    math(EXPR package_count "${package_count} + 1")
    foreach(file IN ITEMS theme.json floor.css floor-dark.css parts.css)
        set(path "${SOURCE}/${theme}/${file}")
        if(NOT EXISTS "${path}")
            if(file STREQUAL "floor-dark.css")
                continue()
            endif()
            message(FATAL_ERROR "Theme package file is missing: ${path}")
        endif()
        file(SIZE "${path}" size)
        if(size EQUAL 0 OR size GREATER 1048576)
            message(FATAL_ERROR "Theme package file ${path} has ${size} bytes; 1 byte to 1 MiB allowed")
        endif()
        file(READ "${path}" hex HEX)
        string(MAKE_C_IDENTIFIER "${theme}_${file}" identifier)
        set(identifier "theme_package_${count}_${identifier}")
        string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${hex}")
        string(APPEND arrays "inline constexpr std::array<unsigned char, ${size}> ${identifier}{{\n${bytes}\n}};\n")
        string(APPEND entries
               "    EmbeddedThemeFile{\"${theme}\", \"${file}\", std::span<const unsigned char>(${identifier})},\n")
        math(EXPR count "${count} + 1")
    endforeach()
endforeach()
if(count EQUAL 0)
    message(FATAL_ERROR "No theme packages are named")
endif()
set(content "// Generated from assets/themes by cmake/embed_theme_packages.cmake; do not edit.\n")
string(APPEND content "// Each built-in theme package's files, then the table of them by theme and path.\n")
string(APPEND content "${arrays}")
string(APPEND content "inline constexpr std::array<EmbeddedThemeFile, ${count}> embedded_theme_files{{\n${entries}}};\n")
string(APPEND content "inline constexpr std::array<EmbeddedThemePackage, ${package_count}> embedded_theme_packages{{\n${records}}};\n")
if(EXISTS "${OUTPUT}")
    file(READ "${OUTPUT}" existing)
    if(existing STREQUAL content)
        return()
    endif()
endif()
file(WRITE "${OUTPUT}" "${content}")
