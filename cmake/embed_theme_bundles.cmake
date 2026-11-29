# Build-time embedding of the images that ship with GUI.Forms itself
# (src/core/resources/bundled_images/bundled_images.hpp), which a theme
# names as url("bundle:<name>"):
#   cmake -DSOURCE=<assets/theme_bundles> -DFILES=<file|file|...> -DOUTPUT=<inc>
#         -P embed_theme_bundles.cmake
# Each file, <SOURCE>/<file>.png, becomes one constexpr byte array, and the
# table bundled_images.cpp reads names each. A file's name is the bundle's
# name, then optionally "@<n>x" for an image drawn at n source pixels per
# logical pixel (window-light@2x.png is the bundle window-light at 2), as
# the light-plane stores are embedded (embed_light_planes.cmake). A missing
# file, or one that does not begin with PNG's signature, fails the build,
# not the program.
cmake_minimum_required(VERSION 3.25)
string(REPLACE "|" ";" FILES "${FILES}")
set(arrays "")
set(entries "")
set(count 0)
set(names "")
foreach(file IN LISTS FILES)
    if(NOT file MATCHES "^([a-z0-9][a-z0-9._-]*)(@([1-8])x)?$")
        message(FATAL_ERROR "Theme bundle file name is malformed: ${file}")
    endif()
    set(name "${CMAKE_MATCH_1}")
    set(scale "${CMAKE_MATCH_3}")
    if(scale STREQUAL "")
        set(scale 1)
    endif()
    if(name IN_LIST names)
        message(FATAL_ERROR "Theme bundle ${name} is named by two files")
    endif()
    list(APPEND names "${name}")
    set(path "${SOURCE}/${file}.png")
    if(NOT EXISTS "${path}")
        message(FATAL_ERROR "Theme bundle image is missing: ${path}")
    endif()
    file(SIZE "${path}" size)
    if(size LESS 33 OR size GREATER 16777216)
        message(FATAL_ERROR "Theme bundle ${file} has ${size} bytes; 33 bytes to 16 MiB allowed")
    endif()
    file(READ "${path}" hex HEX)
    string(SUBSTRING "${hex}" 0 16 magic)
    if(NOT magic STREQUAL "89504e470d0a1a0a")
        message(FATAL_ERROR "Theme bundle ${file} is not a PNG file")
    endif()
    # The C++ identifier: the file name with every other character an
    # underscore, numbered so two names that map alike stay distinct.
    string(MAKE_C_IDENTIFIER "${file}" identifier)
    set(identifier "bundled_image_${count}_${identifier}")
    # Two hex digits a byte, all on one line (CMake's regular expressions
    # have no counted repetition to break it).
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${hex}")
    string(APPEND arrays "inline constexpr std::array<unsigned char, ${size}> ${identifier}{{\n${bytes}\n}};\n")
    string(APPEND entries "    BundledImageRecord{\"${name}\", ${scale}U, std::span<const unsigned char>(${identifier})},\n")
    math(EXPR count "${count} + 1")
endforeach()
if(count EQUAL 0)
    message(FATAL_ERROR "No theme bundle images are named")
endif()
set(content "// Generated from assets/theme_bundles by cmake/embed_theme_bundles.cmake; do not edit.\n")
string(APPEND content "// Each bundled image's PNG bytes, then the table of them by name.\n")
string(APPEND content "${arrays}")
string(APPEND content "inline constexpr std::array<BundledImageRecord, ${count}> bundled_image_records{{\n${entries}}};\n")
# Rewrite only on a change, so unchanged images do not rebuild their users.
if(EXISTS "${OUTPUT}")
    file(READ "${OUTPUT}" existing)
    if(existing STREQUAL content)
        return()
    endif()
endif()
file(WRITE "${OUTPUT}" "${content}")
