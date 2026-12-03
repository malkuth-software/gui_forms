# Refuses a configure whose links would run anything but GUI_FORMS_LLD, the
# lld of the compiler's release that cmake/llvm22.cmake names (owner,
# 2026-11-29: lld on every platform). Included after project(): the
# toolchain file makes it the CMAKE_PROJECT_INCLUDE, so a consumer's
# configure runs it too, and GUI.Forms' CMakeLists.txt includes it as well.
# It runs once per configure and never inside try_compile.
#
# Two looks, each stopping the configure with a FATAL_ERROR that names the
# linker it found:
#   - CMake's own record of the linker, CMAKE_<LANG>_COMPILER_LINKER_ID
#     (CMake 3.29 and later), must be LLD;
#   - on every CMake, the link the compiler driver plans for this
#     configure's linker flags (clang -###, which runs nothing) must run
#     GUI_FORMS_LLD itself: the path the toolchain file gave, or the same
#     program elsewhere (same real path or same SHA-256, as an installed
#     SDK's consumer gets the pinned linker in its own cache). A
#     -DCMAKE_EXE_LINKER_FLAGS with a -fuse-ld or --ld-path of its own, or a
#     CMAKE_LINKER_TYPE naming another linker, is caught here.
include_guard(GLOBAL)
get_property(_gf_check_in_try_compile GLOBAL PROPERTY IN_TRY_COMPILE)
if(_gf_check_in_try_compile OR NOT GUI_FORMS_LLD)
    return()
endif()

get_property(_gf_check_languages GLOBAL PROPERTY ENABLED_LANGUAGES)
set(_gf_check_driver "")
foreach(_gf_check_language IN ITEMS CXX C OBJCXX)
    if(NOT _gf_check_language IN_LIST _gf_check_languages)
        continue()
    endif()
    if(NOT _gf_check_driver)
        set(_gf_check_driver "${CMAKE_${_gf_check_language}_COMPILER}")
        set(_gf_check_driver_language ${_gf_check_language})
    endif()
    if(CMAKE_${_gf_check_language}_COMPILER_LINKER_ID AND
       NOT CMAKE_${_gf_check_language}_COMPILER_LINKER_ID STREQUAL "LLD")
        message(FATAL_ERROR "GUI.Forms links with lld of the compiler's release, ${GUI_FORMS_LLD} "
                            "(cmake/llvm22.cmake), but CMake found that ${_gf_check_language} links with "
                            "${CMAKE_${_gf_check_language}_COMPILER_LINKER} "
                            "(${CMAKE_${_gf_check_language}_COMPILER_LINKER_ID} "
                            "${CMAKE_${_gf_check_language}_COMPILER_LINKER_VERSION}). Remove the setting that "
                            "chooses it (CMAKE_LINKER_TYPE, -fuse-ld or --ld-path in the linker flags) or "
                            "configure a fresh build tree.")
    endif()
endforeach()
if(NOT _gf_check_driver)
    return()
endif()

string(TOUPPER "${CMAKE_BUILD_TYPE}" _gf_check_configuration)
set(_gf_check_flag_text "${CMAKE_EXE_LINKER_FLAGS}")
if(_gf_check_configuration)
    string(APPEND _gf_check_flag_text " ${CMAKE_EXE_LINKER_FLAGS_${_gf_check_configuration}}")
endif()
separate_arguments(_gf_check_flags UNIX_COMMAND "${_gf_check_flag_text}")
# CMAKE_LINKER_TYPE's flag, as CMake adds it to every link (CMake 3.29 and
# later; a TOOL-mode type names a program rather than a flag).
if(CMAKE_LINKER_TYPE AND
   DEFINED CMAKE_${_gf_check_driver_language}_USING_LINKER_${CMAKE_LINKER_TYPE} AND
   NOT CMAKE_${_gf_check_driver_language}_USING_LINKER_MODE STREQUAL "TOOL")
    separate_arguments(_gf_check_type_flags UNIX_COMMAND
                       "${CMAKE_${_gf_check_driver_language}_USING_LINKER_${CMAKE_LINKER_TYPE}}")
    list(PREPEND _gf_check_flags ${_gf_check_type_flags})
endif()
execute_process(
    COMMAND "${_gf_check_driver}" ${_gf_check_flags} "-###" -x c++ /dev/null
            -o "${CMAKE_BINARY_DIR}/CMakeFiles/gui_forms_linker_probe"
    RESULT_VARIABLE _gf_check_result OUTPUT_VARIABLE _gf_check_output ERROR_VARIABLE _gf_check_jobs)
# Each planned job is a line ' "<program>" "<argument>" ...'; the compile
# comes first, then the link (a dsymutil job, which only -g adds, is not
# the link).
string(REGEX MATCHALL "\n \"[^\"]+\"" _gf_check_programs "\n${_gf_check_output}\n${_gf_check_jobs}")
set(_gf_check_linker "")
foreach(_gf_check_program IN LISTS _gf_check_programs)
    string(REGEX REPLACE "^\n \"([^\"]+)\"$" "\\1" _gf_check_program "${_gf_check_program}")
    get_filename_component(_gf_check_program_name "${_gf_check_program}" NAME)
    if(NOT _gf_check_program_name MATCHES "^dsymutil")
        set(_gf_check_linker "${_gf_check_program}")
    endif()
endforeach()
if(NOT _gf_check_result EQUAL 0 OR NOT _gf_check_linker)
    message(FATAL_ERROR "GUI.Forms could not ask ${_gf_check_driver} which linker its links run "
                        "(cmake/llvm22-check-linker.cmake): ${_gf_check_jobs}")
endif()
# The planned linker is GUI_FORMS_LLD when it is the same program, not only
# the same path: a consumer configured through an installed SDK gets the
# pinned ld64.lld (checked against the pin's SHA-256 by cmake/llvm22.cmake)
# in its own build tree's cache, while its toolchain flags may name the copy
# another cache holds. The same path, the same file through links, or the
# same SHA-256 is the same linker.
set(_gf_check_same_linker FALSE)
if(_gf_check_linker STREQUAL GUI_FORMS_LLD)
    set(_gf_check_same_linker TRUE)
elseif(EXISTS "${_gf_check_linker}" AND EXISTS "${GUI_FORMS_LLD}")
    file(REAL_PATH "${_gf_check_linker}" _gf_check_linker_real)
    file(REAL_PATH "${GUI_FORMS_LLD}" _gf_check_lld_real)
    if(_gf_check_linker_real STREQUAL _gf_check_lld_real)
        set(_gf_check_same_linker TRUE)
    else()
        file(SHA256 "${_gf_check_linker_real}" _gf_check_linker_sha256)
        file(SHA256 "${_gf_check_lld_real}" _gf_check_lld_sha256)
        if(_gf_check_linker_sha256 STREQUAL _gf_check_lld_sha256)
            set(_gf_check_same_linker TRUE)
            message(STATUS "GUI.Forms: the links run ${_gf_check_linker}, the same program as ${GUI_FORMS_LLD} "
                           "(SHA-256 ${_gf_check_lld_sha256})")
        endif()
    endif()
endif()
if(NOT _gf_check_same_linker)
    message(FATAL_ERROR "GUI.Forms links with lld of the compiler's release, ${GUI_FORMS_LLD} "
                        "(cmake/llvm22.cmake), but this configure's links run ${_gf_check_linker}. Remove the "
                        "setting that chooses it (CMAKE_LINKER_TYPE, -fuse-ld or --ld-path in "
                        "CMAKE_EXE_LINKER_FLAGS) or configure a fresh build tree.")
endif()
message(STATUS "GUI.Forms links with ${GUI_FORMS_LLD}")
