# Run at the end of the SDK's install (install(SCRIPT), CMakeLists.txt): the
# tools an application's configure runs (cmake/HostTools.cmake, the tools
# marked `sdk`) are in the installed bin/, each an executable of the SDK's own
# platform. A tool that is missing, or built for another platform, is a
# warning that names the tool and the platform; the install goes on.
#
# Read from the configure (the variables the install script sets first):
#   GF_SDK_TOOLS      the tools' file names, without a suffix
#   GF_SDK_BINDIR     bin/, relative to the install prefix
#   GF_SDK_SUFFIX     the executable suffix (.exe on Windows)
#   GF_SDK_SYSTEM     CMAKE_SYSTEM_NAME
#   GF_SDK_PROCESSOR  CMAKE_SYSTEM_PROCESSOR
#   GF_SDK_REPORT     a file the check writes: one line a problem, empty when
#                     none. main's SDK publication refuses an SDK whose
#                     report has a line (native-platform.yml, the SDK
#                     archive); every other install only warns.
#
# The platform is read from each file's header: ELF (Linux, FreeBSD) e_machine,
# Mach-O (macOS) cputype, PE (Windows) the COFF header's Machine.

set(_gf_report_lines "")
function(_gf_report)
    if(GF_SDK_REPORT)
        file(WRITE "${GF_SDK_REPORT}" "${_gf_report_lines}")
    endif()
endfunction()

if(GF_SDK_SYSTEM STREQUAL "Emscripten")
    # A browser SDK runs no tool of its own; its builds take a native SDK's.
    _gf_report()
    return()
endif()

string(TOLOWER "${GF_SDK_PROCESSOR}" _gf_processor)
if(_gf_processor MATCHES "^(x86_64|amd64|x64)$")
    set(_gf_arch x64)
elseif(_gf_processor MATCHES "^(aarch64|arm64)$")
    set(_gf_arch arm64)
else()
    set(_gf_arch "")
endif()
if(GF_SDK_SYSTEM STREQUAL "Darwin")
    set(_gf_format macho)
    set(_gf_platform "macOS ${_gf_arch}")
elseif(GF_SDK_SYSTEM STREQUAL "Windows")
    set(_gf_format pe)
    set(_gf_platform "Windows ${_gf_arch}")
else()
    set(_gf_format elf)
    set(_gf_platform "${GF_SDK_SYSTEM} ${_gf_arch}")
endif()
if(NOT _gf_arch)
    message(WARNING "GUI.Forms SDK: the build-time tools are not checked: no known architecture for "
                    "CMAKE_SYSTEM_PROCESSOR '${GF_SDK_PROCESSOR}' (cmake/CheckSdkTools.cmake)")
    set(_gf_report_lines "the build-time tools are not checked: no known architecture for ${GF_SDK_PROCESSOR}\n")
    _gf_report()
    return()
endif()

# A little-endian unsigned number of `bytes` bytes at `offset` of `hex` (the
# file's head as file(READ HEX) gives it).
function(_gf_le variable hex offset bytes)
    set(_gf_value 0)
    math(EXPR _gf_last "${offset} + ${bytes} - 1")
    foreach(_gf_index RANGE ${_gf_last} ${offset} -1)
        math(EXPR _gf_at "${_gf_index} * 2")
        string(SUBSTRING "${hex}" ${_gf_at} 2 _gf_byte)
        math(EXPR _gf_value "(${_gf_value} << 8) + 0x${_gf_byte}")
    endforeach()
    set(${variable} ${_gf_value} PARENT_SCOPE)
endfunction()

# `variable`: "<format> <arch>" of the executable at `path`, or "" when its
# header is none of the three.
function(_gf_executable_kind variable path)
    set(${variable} "" PARENT_SCOPE)
    file(READ "${path}" _gf_head LIMIT 4096 HEX)
    string(LENGTH "${_gf_head}" _gf_length)
    if(_gf_length LESS 128)
        return()
    endif()
    string(SUBSTRING "${_gf_head}" 0 8 _gf_magic)
    if(_gf_magic STREQUAL "7f454c46")
        _gf_le(_gf_machine "${_gf_head}" 18 2)
        set(_gf_kind "elf other")
        if(_gf_machine EQUAL 62)
            set(_gf_kind "elf x64")
        elseif(_gf_machine EQUAL 183)
            set(_gf_kind "elf arm64")
        endif()
    elseif(_gf_magic STREQUAL "cffaedfe")
        _gf_le(_gf_cpu "${_gf_head}" 4 4)
        set(_gf_kind "macho other")
        if(_gf_cpu EQUAL 16777223)
            set(_gf_kind "macho x64")
        elseif(_gf_cpu EQUAL 16777228)
            set(_gf_kind "macho arm64")
        endif()
    elseif(_gf_magic MATCHES "^4d5a")
        _gf_le(_gf_pe "${_gf_head}" 60 4)
        math(EXPR _gf_need "(${_gf_pe} + 6) * 2")
        if(_gf_length LESS _gf_need)
            return()
        endif()
        math(EXPR _gf_machine_at "${_gf_pe} + 4")
        _gf_le(_gf_machine "${_gf_head}" ${_gf_machine_at} 2)
        set(_gf_kind "pe other")
        if(_gf_machine EQUAL 34404)
            set(_gf_kind "pe x64")
        elseif(_gf_machine EQUAL 43620)
            set(_gf_kind "pe arm64")
        endif()
    else()
        return()
    endif()
    set(${variable} "${_gf_kind}" PARENT_SCOPE)
endfunction()

set(_gf_bin "$ENV{DESTDIR}${CMAKE_INSTALL_PREFIX}/${GF_SDK_BINDIR}")
set(_gf_want "${_gf_format} ${_gf_arch}")
set(_gf_problems 0)
foreach(_gf_tool IN LISTS GF_SDK_TOOLS)
    set(_gf_path "${_gf_bin}/${_gf_tool}${GF_SDK_SUFFIX}")
    if(NOT EXISTS "${_gf_path}")
        message(WARNING "GUI.Forms SDK (${_gf_platform}): ${_gf_tool}${GF_SDK_SUFFIX} is missing from bin/: "
                        "an application's configure that runs it fails on this platform (cmake/HostTools.cmake)")
        math(EXPR _gf_problems "${_gf_problems} + 1")
        string(APPEND _gf_report_lines "${_gf_platform}: ${_gf_tool}${GF_SDK_SUFFIX} is missing from bin/\n")
        continue()
    endif()
    _gf_executable_kind(_gf_kind "${_gf_path}")
    if(NOT _gf_kind STREQUAL _gf_want)
        if(NOT _gf_kind)
            set(_gf_kind "not an executable")
        endif()
        message(WARNING "GUI.Forms SDK (${_gf_platform}): bin/${_gf_tool}${GF_SDK_SUFFIX} is ${_gf_kind}, not "
                        "${_gf_want}: it does not run where this SDK is used (cmake/HostTools.cmake)")
        math(EXPR _gf_problems "${_gf_problems} + 1")
        string(APPEND _gf_report_lines "${_gf_platform}: bin/${_gf_tool}${GF_SDK_SUFFIX} is ${_gf_kind}, not ${_gf_want}\n")
    endif()
endforeach()
_gf_report()
list(LENGTH GF_SDK_TOOLS _gf_count)
if(_gf_problems EQUAL 0)
    message(STATUS "GUI.Forms SDK (${_gf_platform}): the ${_gf_count} build-time tools in bin/ are ${_gf_want}")
endif()
