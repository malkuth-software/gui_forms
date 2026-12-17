# Read after CMake's Windows platform rules (CMAKE_USER_MAKE_RULES_OVERRIDE,
# set by cmake/llvm-windows-msvc.cmake):
# a program is linked without an import library, and a program's own
# link options can turn off CMake's manifest embedding.
#
# STXlib's C library exports stxlib_libc_program_exit from every image,
# programs included, so that a DLL's exit can reach the program's
# (src/hosted/windows/libc/startup.cpp). CMake's executable link rule
# (Platform/Windows-Clang.cmake) passes /implib:<TARGET_IMPLIB> to every
# program, so lld-link wrote <program>.lib beside each one. On RAVEN, the
# font pack tool's import library overwrote the static stx_fontpack.lib
# of the same base name. A program's import library is never linked
# against: no program in the family sets ENABLE_EXPORTS. So the rule drops
# the option, and no program is given an import library to write. The export
# stays in the image, where GetProcAddress finds it.
#
# CMAKE_<LANG>_LINK_EXECUTABLE is not a cache entry. CMake sets it on every
# configure from the platform module, then reads this file, so the edit
# holds for a fresh cache and an existing one alike.
foreach(_gf_lang IN ITEMS C CXX)
    if(DEFINED CMAKE_${_gf_lang}_LINK_EXECUTABLE)
        # The GNU-style clang driver passes it through -Xlinker; clang-cl
        # and link.exe-style rules spell it bare.
        string(REPLACE " -Xlinker /implib:<TARGET_IMPLIB>" "" _gf_rule "${CMAKE_${_gf_lang}_LINK_EXECUTABLE}")
        string(REPLACE " /implib:<TARGET_IMPLIB>" "" _gf_rule "${_gf_rule}")
        # CMake's own manifest moves in front of the program's link flags.
        # The rule ends with /MANIFEST:EMBED, after <LINK_FLAGS>, and lld-link
        # takes the last /MANIFEST option. That way no program could turn the
        # embedding off: gui_forms_application_identity's /MANIFEST:NO was
        # overridden, and its .rc's RT_MANIFEST 1 collided with lld-link's
        # (duplicate resource: type MANIFEST, ID 24). Moved, the option stays
        # the default for every program, and a target's LINK_OPTIONS come
        # after it.
        if(_gf_rule MATCHES " -Xlinker /MANIFEST:EMBED")
            string(REPLACE " -Xlinker /MANIFEST:EMBED" "" _gf_rule "${_gf_rule}")
            string(REPLACE "<LINK_FLAGS>" "-Xlinker /MANIFEST:EMBED <LINK_FLAGS>" _gf_rule "${_gf_rule}")
        endif()
        # Dropping /implib names no file, but lld-link still writes
        # <program>.lib for any image that exports a symbol, and every
        # program exports stxlib_libc_program_exit. /noimplib stops it. It
        # goes in front of <LINK_FLAGS>, so a target that wants an import
        # library could still ask for one after it.
        if(_gf_rule MATCHES "-Xlinker ")
            string(REPLACE "<LINK_FLAGS>" "-Xlinker /noimplib <LINK_FLAGS>" _gf_rule "${_gf_rule}")
        else()
            string(REPLACE "<LINK_FLAGS>" "/noimplib <LINK_FLAGS>" _gf_rule "${_gf_rule}")
        endif()
        set(CMAKE_${_gf_lang}_LINK_EXECUTABLE "${_gf_rule}")
    endif()
endforeach()
unset(_gf_rule)
unset(_gf_lang)
