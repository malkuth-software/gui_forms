# The static web build (GUI_FORMS_WEB_STATIC; docs/user/web-static.md): a
# browser program with one thread, the page's, and no heap that grows.
#
#   - No threads: every unit, the stx package's included, is compiled and
#     linked without -pthread (cmake/emscripten.cmake), so the module needs
#     no SharedArrayBuffer and its page no cross-origin isolation. The
#     program runs on the page's thread: the host (src/surface/web/
#     application/web_region_host.cpp) starts the run, and the page makes
#     its turns (src/host/surface/manager/surface_host.hpp,
#     start_surface_application). There is no PROXY_TO_PTHREAD and no
#     presenter thread; each window's raster is uploaded on the page's
#     animation frame.
#   - Windows in page elements: each window sits in the element whose
#     data-gf-window names its stable id (web_region_host.hpp).
#   - Fixed memory: STXlib's allocator serves from one block in the image's
#     static storage, GUI_FORMS_WEB_STATIC_MEMORY_BYTES large
#     (STXLIB_MINMALLOCPP_FIXED_REGION=static), and refuses once it is full;
#     the module's linear memory is GUI_FORMS_WEB_STATIC_LINEAR_BYTES from
#     the start and never grows (INITIAL_MEMORY = MAXIMUM_MEMORY, no
#     ALLOW_MEMORY_GROWTH). It holds the image (the block among its zeroed
#     data), the stack and Emscripten's malloc, which serves the C code and
#     the page's own copies (a fetched file). An allocation past either ends
#     the program with a diagnostic (ABORTING_MALLOC; GUI.Forms' structures
#     fail fast), never a larger memory.
#
# Size both from a census of the program's peak (docs/user/web-static.md,
# "Sizing the memory"): gfMemory() in the page reports the block's committed
# peak and Emscripten malloc's arena.
#
# Included from CMakeLists.txt after the options it settles, and read by the
# toolchain file through the cache (GUI_FORMS_WEB_STATIC).

option(GUI_FORMS_WEB_STATIC "Build the static web host: one thread, windows in page elements, fixed memory" OFF)
set(GUI_FORMS_WEB_STATIC_MEMORY_BYTES 67108864 CACHE STRING
    "With GUI_FORMS_WEB_STATIC: STXlib's fixed block in bytes (a multiple of 4096)")
set(GUI_FORMS_WEB_STATIC_LINEAR_BYTES 134217728 CACHE STRING
    "With GUI_FORMS_WEB_STATIC: the module's linear memory in bytes, fixed (a multiple of 65536)")
set(GUI_FORMS_WEB_STATIC_STACK_BYTES 4194304 CACHE STRING
    "With GUI_FORMS_WEB_STATIC: the program's stack in bytes")
# The window rasters' own address space: the block's growable area
# (STXLIB_MINMALLOCPP_FIXED_GROWABLE_BYTES), apart from the heap, so no other
# allocation takes their room. A window in a page element reserves its
# raster for the element at the page's scale (src/render/skia/raster/
# skia_raster.cpp), and a larger element moves it to a new reservation, the
# old one held until the move ends: size the area for the page's windows'
# rasters, twice the largest of them. Its commits count against
# GUI_FORMS_WEB_STATIC_MEMORY_BYTES; the area itself lies in the image
# beside the block, in the linear memory.
set(GUI_FORMS_WEB_STATIC_GROWABLE_BYTES 16777216 CACHE STRING
    "With GUI_FORMS_WEB_STATIC: the block's growable area for the window rasters in bytes (a multiple of 65536)")

set(GUI_FORMS_WEB_STATIC_STX_ARGUMENTS)
if(NOT GUI_FORMS_WEB_STATIC)
    return()
endif()
if(NOT EMSCRIPTEN)
    message(FATAL_ERROR "GUI_FORMS_WEB_STATIC is a browser build: it needs the Emscripten toolchain (cmake/emscripten.cmake)")
endif()
if(GUI_FORMS_HIGH_INTEGRITY_MEMORY AND NOT GUI_FORMS_HIGH_INTEGRITY_MEMORY STREQUAL "OFF")
    message(FATAL_ERROR "GUI_FORMS_WEB_STATIC chooses STXlib's block itself; leave GUI_FORMS_HIGH_INTEGRITY_MEMORY OFF")
endif()
foreach(_gf_static_size IN ITEMS GUI_FORMS_WEB_STATIC_MEMORY_BYTES GUI_FORMS_WEB_STATIC_LINEAR_BYTES
                                 GUI_FORMS_WEB_STATIC_STACK_BYTES GUI_FORMS_WEB_STATIC_GROWABLE_BYTES)
    if(NOT ${_gf_static_size} MATCHES "^[0-9]+$")
        message(FATAL_ERROR "${_gf_static_size} must be a decimal byte count")
    endif()
endforeach()
math(EXPR _gf_static_granule "${GUI_FORMS_WEB_STATIC_MEMORY_BYTES} % 4096")
math(EXPR _gf_static_page "${GUI_FORMS_WEB_STATIC_LINEAR_BYTES} % 65536")
math(EXPR _gf_static_growable_page "${GUI_FORMS_WEB_STATIC_GROWABLE_BYTES} % 65536")
if(NOT _gf_static_granule EQUAL 0 OR NOT _gf_static_page EQUAL 0 OR NOT _gf_static_growable_page EQUAL 0)
    message(FATAL_ERROR "GUI_FORMS_WEB_STATIC_MEMORY_BYTES must be a multiple of 4096, and "
                        "GUI_FORMS_WEB_STATIC_LINEAR_BYTES and GUI_FORMS_WEB_STATIC_GROWABLE_BYTES of 65536")
endif()
# STXlib's 16 MiB regions on wasm32: the block spans its budget rounded up to
# whole regions, plus one region of alignment slack, then the growable area
# at a 64 KiB boundary (STXlib's minmallocpp_os_fixed.cpp), all of it in the
# image.
math(EXPR _gf_static_span "((${GUI_FORMS_WEB_STATIC_MEMORY_BYTES} + 16777215) / 16777216 + 1) * 16777216 + 65536 + ${GUI_FORMS_WEB_STATIC_GROWABLE_BYTES}")
math(EXPR _gf_static_room "${GUI_FORMS_WEB_STATIC_LINEAR_BYTES} - ${_gf_static_span} - ${GUI_FORMS_WEB_STATIC_STACK_BYTES}")
if(_gf_static_room LESS 8388608)
    message(FATAL_ERROR "GUI_FORMS_WEB_STATIC_LINEAR_BYTES (${GUI_FORMS_WEB_STATIC_LINEAR_BYTES}) leaves less than 8 MiB "
                        "beside STXlib's block (${_gf_static_span} bytes spanned) and the stack for the image's other "
                        "data and Emscripten's malloc")
endif()
list(APPEND GUI_FORMS_WEB_STATIC_STX_ARGUMENTS
     -DGUI_FORMS_WEB_STATIC=ON
     -DSTXLIB_EMSCRIPTEN_THREADS=OFF
     -DSTXLIB_ALLOCATOR=stx_minmallocpp
     -DSTXLIB_MINMALLOCPP_FIXED_REGION=static
     -DSTXLIB_MINMALLOCPP_FIXED_BYTES=${GUI_FORMS_WEB_STATIC_MEMORY_BYTES}
     -DSTXLIB_MINMALLOCPP_FIXED_GROWABLE_BYTES=${GUI_FORMS_WEB_STATIC_GROWABLE_BYTES}
     # STXlib makes its XML bounded-only by default over a fixed block; the
     # static build keeps GUI.Forms' ordinary XML (bounded storage is the
     # high-integrity configuration's, cmake/HighIntegrity.cmake).
     -DSTXLIB_XML_BOUNDED_ONLY=OFF)
message(STATUS "GUI.Forms static web build: one thread, STXlib's block ${GUI_FORMS_WEB_STATIC_MEMORY_BYTES} bytes "
               "with a ${GUI_FORMS_WEB_STATIC_GROWABLE_BYTES}-byte growable area "
               "(${_gf_static_span} spanned), linear memory ${GUI_FORMS_WEB_STATIC_LINEAR_BYTES} bytes, fixed")
