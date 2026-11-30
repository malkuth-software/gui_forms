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
# compiled, as any package's are.
cmake_minimum_required(VERSION 3.25)
string(REPLACE "|" ";" THEMES "${THEMES}")
set(arrays "")
set(entries "")
set(count 0)
foreach(theme IN LISTS THEMES)
    if(NOT theme MATCHES "^[a-z0-9][a-z0-9-]*$")
        message(FATAL_ERROR "Theme package name is malformed: ${theme}")
    endif()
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
if(EXISTS "${OUTPUT}")
    file(READ "${OUTPUT}" existing)
    if(existing STREQUAL content)
        return()
    endif()
endif()
file(WRITE "${OUTPUT}" "${content}")
