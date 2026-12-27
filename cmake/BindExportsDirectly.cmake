# Calls between a shared library's own exported functions bind directly
# (docs/building/index.md). On ELF (Linux, FreeBSD, Haiku) a function of
# default visibility in position-independent code may be interposed by a
# definition earlier in the lookup order, so the compiler must call it
# through the PLT and may not inline it into its callers in the library;
# -fno-semantic-interposition lets it assume the library's own definition.
# Mach-O and PE bind them directly already. Interposing GUI.Forms' symbols
# is unsupported. Static archives and programs need nothing: their calls
# bind at the final link. The C ABI library (cmake/CAbi.cmake) is the one
# shared library; its object libraries get the option too, since their
# objects are compiled once for it.
include_guard(GLOBAL)
include(CheckCXXCompilerFlag)
check_cxx_compiler_flag(-fno-semantic-interposition GUI_FORMS_HAS_NO_SEMANTIC_INTERPOSITION)

function(gui_forms_bind_exports_directly)
    if(NOT GUI_FORMS_HAS_NO_SEMANTIC_INTERPOSITION OR NOT CMAKE_SYSTEM_NAME MATCHES "^(Linux|FreeBSD|Haiku)$")
        return()
    endif()
    foreach(target IN LISTS ARGN)
        target_compile_options(${target} PRIVATE
            "$<BUILD_INTERFACE:$<$<COMPILE_LANGUAGE:C,CXX>:-fno-semantic-interposition>>")
    endforeach()
endfunction()
