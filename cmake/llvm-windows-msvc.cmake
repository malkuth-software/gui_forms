# The Windows MSVC targets, x86_64-pc-windows-msvc (windows-x64) and
# aarch64-pc-windows-msvc (windows-arm64, owner 2026-12-05), compiled by the pinned
# LLVM 23 clang (never the MSVC compiler) and linked by lld-link (owner
# decision, 2026-11-15). Pass to the provider and the consumer:
#   -DCMAKE_TOOLCHAIN_FILE=.../llvm-windows-msvc.cmake
#
# Stage B (this file today): Microsoft's startup objects (always static)
# and vcruntime over the UCRT DLL, the one dynamic system C library. Two
# runtime forms, GUI_FORMS_MSVC_VCRUNTIME:
#   DLL (default; the EH runtime study's Stage 0, MSVC_ABI_EH_RUNTIME_STUDY.md
#     section 6): /MD objects, vcruntime140.dll and the UCRT DLL imported;
#   STATIC: the "hybrid" runtime, /MT objects (libcmt's startup,
#     libvcruntime) with the static UCRT exchanged for the UCRT DLL's import
#     library at the link, so a program imports no runtime DLL but the UCRT.
# The C++ library is LLVM's libc++ 23, static (GUI_FORMS_LIBCXX_PREFIX,
# below), or temporarily Microsoft's STL (msvcp140.dll with DLL, libcpmt with
# STATIC) where no libc++ for this target is given. GUI_FORMS_MSVC_RUNTIME=OWN
# (cmake/llvm-windows-msvc-own.cmake, the no-MinGW switch) replaces all of
# it, headers included, with STXlib's own pieces over the UCRT DLL.
#
# The Visual C++ tools and the Windows SDK are located, never hard-coded:
# the Visual Studio installation by vswhere (the newest one carrying the x64
# tools), its default tools version from
# VC/Auxiliary/Build/Microsoft.VCToolsVersion.default.txt, and the SDK root
# and version from the registry key the SDK installer writes
# (HKLM\SOFTWARE\Microsoft\Microsoft SDKs\Windows\v10.0, 32-bit view:
# InstallationFolder and ProductVersion). GUI_FORMS_MSVC_TOOLS_DIR,
# GUI_FORMS_WINDOWS_SDK_DIR and GUI_FORMS_WINDOWS_SDK_VERSION override them.
#
# The driver receives the locations as -Xmicrosoft-visualc-tools-root,
# -Xmicrosoft-windows-sdk-root and -Xmicrosoft-windows-sdk-version, the GNU
# driver's spelling of clang-cl's /vctoolsdir, /winsdkdir and /winsdkversion.
# It then searches clang's own resource headers first and the tools' and the
# SDK's include directories (VC include, ucrt, shared, um, winrt, cppwinrt)
# after them, as system headers, and passes the matching library directories
# to lld-link. Plain -isystem flags would put the tools' intrin.h and
# stddef.h ahead of clang's. Neither INCLUDE nor LIB from the environment is
# read once the roots are given.

# --- the architecture -------------------------------------------------------------
# GUI_FORMS_WINDOWS_ARCH, x64 or arm64: the cache entry, else the
# environment's GUI_FORMS_WINDOWS_ARCH or HARNESS_WINDOWS_ARCH (CI sets one
# for every Windows job), else the host's native machine as the harness
# recorded it (HARNESS_WINDOWS_NATIVE_ARCH; an x64 cmake.exe on an arm64 host
# runs under emulation and cannot tell),
# else x64. Environment variables as well as the cache entry, so that
# try_compile's projects see the same target. No -march: windows-arm64 builds
# clang's armv8-a, as our other arm64 targets (owner, 2026-12-05, D3).
#
# x64 is exactly what it was: CMAKE_SYSTEM_NAME stays unset (setting it
# marks a build as cross compiling), and the host, Windows x64, runs what
# this target builds (the form compiler, the tests); a cross build from
# another host names the system in a wrapper (tools/own_runtime.py).
# arm64 sets CMAKE_SYSTEM_PROCESSOR to ARM64, which the products branch on
# (hardening, the import-library machine, Skia's trap), and so must set
# CMAKE_SYSTEM_NAME too: CMake replaces a toolchain's processor with the
# host's (AMD64 under emulation) unless the system is named
# (CMakeDetermineSystem.cmake). On an arm64 Windows host the build is still
# native: CMAKE_CROSSCOMPILING is set FALSE, and the host runs what it
# builds.
set(_gf_windows_arch "${GUI_FORMS_WINDOWS_ARCH}")
foreach(_gf_arch_variable IN ITEMS GUI_FORMS_WINDOWS_ARCH HARNESS_WINDOWS_ARCH HARNESS_WINDOWS_NATIVE_ARCH)
    if(NOT _gf_windows_arch AND DEFINED ENV{${_gf_arch_variable}})
        set(_gf_windows_arch "$ENV{${_gf_arch_variable}}")
    endif()
endforeach()
if(NOT _gf_windows_arch)
    set(_gf_windows_arch "x64")
endif()
string(TOLOWER "${_gf_windows_arch}" _gf_windows_arch)
if(_gf_windows_arch STREQUAL "x64")
    set(GUI_FORMS_WINDOWS_TARGET "x86_64-pc-windows-msvc")
elseif(_gf_windows_arch STREQUAL "arm64")
    set(GUI_FORMS_WINDOWS_TARGET "aarch64-pc-windows-msvc")
    set(CMAKE_SYSTEM_NAME Windows)
    set(CMAKE_SYSTEM_PROCESSOR ARM64)
    if(CMAKE_HOST_WIN32 AND "$ENV{HARNESS_WINDOWS_NATIVE_ARCH}" STREQUAL "arm64")
        set(CMAKE_CROSSCOMPILING FALSE)
        if(NOT DEFINED CMAKE_SYSTEM_VERSION)
            set(CMAKE_SYSTEM_VERSION "${CMAKE_HOST_SYSTEM_VERSION}")
        endif()
    endif()
else()
    message(FATAL_ERROR "GUI_FORMS_WINDOWS_ARCH is x64 or arm64, not ${_gf_windows_arch}")
endif()
# The architecture's name in the Visual C++ and SDK library directories and
# for llvm-lib /machine: (x64, arm64), and llvm-dlltool's -m.
set(GUI_FORMS_WINDOWS_ARCH "${_gf_windows_arch}" CACHE STRING "The Windows target: x64 or arm64 (cmake/llvm-windows-msvc.cmake)")
set(GUI_FORMS_WINDOWS_MACHINE "${_gf_windows_arch}")
if(_gf_windows_arch STREQUAL "arm64")
    set(GUI_FORMS_WINDOWS_DLLTOOL_MACHINE "arm64")
else()
    set(GUI_FORMS_WINDOWS_DLLTOOL_MACHINE "i386:x86-64")
endif()
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES GUI_FORMS_WINDOWS_ARCH)

# CC/CXX names intentionally match ccache's content-checked compiler identity
# (cmake/llvm.cmake). On a windows-arm64 host the harness restores LLVM's
# own native arm64 LLVM 23.1.7 and names its bin directory in
# GUI_FORMS_WINDOWS_LLVM_BIN (template_harness windows_toolchain.py), which is
# searched first; elsewhere the variable is unset and PATH decides as before.
set(_gf_llvm_hint "")
if(DEFINED ENV{GUI_FORMS_WINDOWS_LLVM_BIN})
    file(TO_CMAKE_PATH "$ENV{GUI_FORMS_WINDOWS_LLVM_BIN}" _gf_llvm_hint)
endif()
find_program(_gf_clang NAMES clang HINTS ${_gf_llvm_hint} REQUIRED)
find_program(_gf_clangxx NAMES clang++ HINTS ${_gf_llvm_hint} REQUIRED)
get_filename_component(_gf_llvm_bin "${_gf_clang}" DIRECTORY)
# lld-link, in this order: a preset cache value (-D_gf_lld_link=<path>, or a
# wrapper toolchain file's cache entry, as tools/own_runtime.py writes on a
# cross build); the GUI_FORMS_LLD_LINK environment variable; clang's own bin
# directory (LLVM's own release archive on Windows CI, LLVM's own packages); Homebrew's
# lld@23 keg beside llvm@23, where Homebrew keeps lld since it split it out of
# llvm (LLVM 23); then PATH.
if(NOT _gf_lld_link AND DEFINED ENV{GUI_FORMS_LLD_LINK})
    file(TO_CMAKE_PATH "$ENV{GUI_FORMS_LLD_LINK}" _gf_lld_link_given)
    if(NOT EXISTS "${_gf_lld_link_given}")
        message(FATAL_ERROR "GUI_FORMS_LLD_LINK is ${_gf_lld_link_given}, which does not exist")
    endif()
    set(_gf_lld_link "${_gf_lld_link_given}" CACHE FILEPATH "LLVM COFF linker" FORCE)
endif()
file(REAL_PATH "${_gf_clang}" _gf_clang_real)
get_filename_component(_gf_llvm_bin_real "${_gf_clang_real}" DIRECTORY)
# <prefix>/opt/llvm@23/bin -> <prefix>/opt/lld@23/bin, and
# <prefix>/Cellar/llvm@23/<version>/bin -> <prefix>/opt/lld@23/bin. Taken
# apart by name (cmake_path), not through "..", which the file system would
# resolve after following opt/llvm@23's symbolic link (cmake/llvm.cmake).
cmake_path(GET _gf_llvm_bin PARENT_PATH _gf_lld_keg)
cmake_path(GET _gf_lld_keg PARENT_PATH _gf_lld_keg)
set(_gf_lld_hints "${_gf_llvm_bin}" "${_gf_llvm_bin_real}" "${_gf_lld_keg}/lld@23/bin")
set(_gf_lld_keg "${_gf_llvm_bin_real}")
foreach(_gf_level RANGE 1 4)
    cmake_path(GET _gf_lld_keg PARENT_PATH _gf_lld_keg)
endforeach()
list(APPEND _gf_lld_hints "${_gf_lld_keg}/opt/lld@23/bin")
find_program(_gf_lld_link NAMES lld-link HINTS ${_gf_lld_hints} NO_DEFAULT_PATH)
find_program(_gf_lld_link NAMES lld-link)
if(NOT _gf_lld_link)
    message(FATAL_ERROR "No lld-link from LLVM 23 beside ${_gf_clang}, in Homebrew's lld@23 or on PATH. "
                        "Install lld 23 (Homebrew: lld@23; Windows: LLVM's own release archive), or name it with "
                        "-D_gf_lld_link=<path> or the GUI_FORMS_LLD_LINK environment variable.")
endif()
# The driver finds lld-link beside itself, then on PATH; when it lives
# elsewhere (Homebrew's lld@23), -B names its directory to every link.
get_filename_component(_gf_lld_link_bin "${_gf_lld_link}" DIRECTORY)
file(REAL_PATH "${_gf_lld_link_bin}" _gf_lld_link_bin_real)
if(_gf_lld_link_bin_real STREQUAL _gf_llvm_bin_real OR _gf_lld_link_bin STREQUAL _gf_llvm_bin)
    set(_gf_lld_driver_flags "")
else()
    set(_gf_lld_driver_flags " \"-B${_gf_lld_link_bin}\"")
endif()
find_program(_gf_llvm_ar NAMES llvm-ar HINTS "${_gf_llvm_bin}" NO_DEFAULT_PATH REQUIRED)
find_program(_gf_llvm_ranlib NAMES llvm-ranlib HINTS "${_gf_llvm_bin}" NO_DEFAULT_PATH REQUIRED)
find_program(_gf_llvm_lib NAMES llvm-lib HINTS "${_gf_llvm_bin}" NO_DEFAULT_PATH REQUIRED)
find_program(_gf_llvm_rc NAMES llvm-rc HINTS "${_gf_llvm_bin}" NO_DEFAULT_PATH REQUIRED)
find_program(_gf_llvm_mt NAMES llvm-mt HINTS "${_gf_llvm_bin}" NO_DEFAULT_PATH)
set(CMAKE_C_COMPILER "${_gf_clang}" CACHE FILEPATH "LLVM C driver")
set(CMAKE_CXX_COMPILER "${_gf_clangxx}" CACHE FILEPATH "LLVM C++ driver")
# The compiler that has our stx target (STXlib's own exceptions, STXlib
# src/hosted/exceptions) is named with its target: GUI_FORMS_WINDOWS_TARGET in
# the environment, <arch>-stx-windows-msvc. When that compiler is the pinned
# one, the two triples above become stx and this goes.
if(DEFINED ENV{GUI_FORMS_WINDOWS_TARGET} AND NOT "$ENV{GUI_FORMS_WINDOWS_TARGET}" STREQUAL "")
    string(REPLACE "-pc-" "-stx-" _gf_stx_target "${GUI_FORMS_WINDOWS_TARGET}")
    if(NOT "$ENV{GUI_FORMS_WINDOWS_TARGET}" STREQUAL "${GUI_FORMS_WINDOWS_TARGET}"
       AND NOT "$ENV{GUI_FORMS_WINDOWS_TARGET}" STREQUAL "${_gf_stx_target}")
        message(FATAL_ERROR "GUI_FORMS_WINDOWS_TARGET is $ENV{GUI_FORMS_WINDOWS_TARGET}; for ${_gf_windows_arch} it is "
                            "${GUI_FORMS_WINDOWS_TARGET} or ${_gf_stx_target}")
    endif()
    set(GUI_FORMS_WINDOWS_TARGET "$ENV{GUI_FORMS_WINDOWS_TARGET}")
endif()
set(CMAKE_C_COMPILER_TARGET "${GUI_FORMS_WINDOWS_TARGET}")
set(CMAKE_CXX_COMPILER_TARGET "${GUI_FORMS_WINDOWS_TARGET}")
set(CMAKE_LINKER "${_gf_lld_link}" CACHE FILEPATH "LLVM COFF linker")
set(CMAKE_LINKER_TYPE LLD)
# CMake's rules for a GNU-style clang driver on this target archive with
# ar's command line (Platform/Windows-Clang.cmake: "<CMAKE_AR> qc"), so the
# archiver is llvm-ar; its COFF archives are what llvm-lib writes.
# llvm-lib makes the import libraries from .def files (GUI_FORMS_LLVM_LIB).
set(CMAKE_AR "${_gf_llvm_ar}" CACHE FILEPATH "LLVM archiver")
set(CMAKE_RANLIB "${_gf_llvm_ranlib}" CACHE FILEPATH "LLVM archive indexer")
set(CMAKE_RC_COMPILER "${_gf_llvm_rc}" CACHE FILEPATH "LLVM resource compiler")
if(_gf_llvm_mt)
    set(CMAKE_MT "${_gf_llvm_mt}" CACHE FILEPATH "LLVM manifest tool")
endif()
set(GUI_FORMS_LLVM_LIB "${_gf_llvm_lib}" CACHE FILEPATH "LLVM import library writer")

# --- the runtime family --------------------------------------------------------
# GUI_FORMS_MSVC_RUNTIME:
#   MICROSOFT (default; the rest of this file): the Visual C++ tools and the
#     Windows SDK, with the startup objects and the exception runtime chosen
#     below (Microsoft's or STXlib's);
#   OWN: STXlib's C library and Windows API headers, startup objects, C++
#     runtime and import libraries, and nothing from the Visual C++ tools,
#     the Windows SDK or MinGW (cmake/llvm-windows-msvc-own.cmake).
# The settings each mode reads reach try_compile's projects too, which read
# this file again.
# Programs are linked without an import library, in both modes
# (cmake/llvm-windows-msvc-rules.cmake, read after the platform's rules).
set(CMAKE_USER_MAKE_RULES_OVERRIDE "${CMAKE_CURRENT_LIST_DIR}/llvm-windows-msvc-rules.cmake")
set(GUI_FORMS_MSVC_RUNTIME "MICROSOFT" CACHE STRING
    "MICROSOFT (Visual C++ tools and Windows SDK) or OWN (STXlib's runtime and headers only)")
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES GUI_FORMS_MSVC_RUNTIME GUI_FORMS_OWN_RUNTIME_SOURCE
     GUI_FORMS_OWN_RUNTIME_PREFIX GUI_FORMS_LIBCXX_PREFIX GUI_FORMS_LINK_MAP)
if(GUI_FORMS_MSVC_RUNTIME STREQUAL "OWN")
    include("${CMAKE_CURRENT_LIST_DIR}/llvm-windows-msvc-own.cmake")
    return()
elseif(NOT GUI_FORMS_MSVC_RUNTIME STREQUAL "MICROSOFT")
    message(FATAL_ERROR "GUI_FORMS_MSVC_RUNTIME is MICROSOFT or OWN, not ${GUI_FORMS_MSVC_RUNTIME}")
endif()

# --- the Visual C++ tools ----------------------------------------------------
if(DEFINED ENV{GUI_FORMS_MSVC_TOOLS_DIR})
    file(TO_CMAKE_PATH "$ENV{GUI_FORMS_MSVC_TOOLS_DIR}" _gf_vc_tools)
else()
    set(_gf_program_files_x86 "$ENV{ProgramFiles\(x86\)}")
    if(NOT _gf_program_files_x86)
        set(_gf_program_files_x86 "C:/Program Files (x86)")
    endif()
    file(TO_CMAKE_PATH "${_gf_program_files_x86}/Microsoft Visual Studio/Installer/vswhere.exe" _gf_vswhere)
    if(NOT EXISTS "${_gf_vswhere}")
        message(FATAL_ERROR "vswhere.exe not found at ${_gf_vswhere}: install Visual Studio with the "
                            "${GUI_FORMS_WINDOWS_MACHINE} C++ tools, or set GUI_FORMS_MSVC_TOOLS_DIR")
    endif()
    if(GUI_FORMS_WINDOWS_MACHINE STREQUAL "arm64")
        set(_gf_vc_component "Microsoft.VisualStudio.Component.VC.Tools.ARM64")
    else()
        set(_gf_vc_component "Microsoft.VisualStudio.Component.VC.Tools.x86.x64")
    endif()
    execute_process(
        COMMAND "${_gf_vswhere}" -latest -products * -requires ${_gf_vc_component}
                -property installationPath -utf8
        OUTPUT_VARIABLE _gf_vs_root OUTPUT_STRIP_TRAILING_WHITESPACE RESULT_VARIABLE _gf_vswhere_result)
    if(NOT _gf_vswhere_result EQUAL 0 OR NOT _gf_vs_root)
        message(FATAL_ERROR "vswhere found no Visual Studio with the ${GUI_FORMS_WINDOWS_MACHINE} C++ tools")
    endif()
    file(TO_CMAKE_PATH "${_gf_vs_root}" _gf_vs_root)
    file(STRINGS "${_gf_vs_root}/VC/Auxiliary/Build/Microsoft.VCToolsVersion.default.txt" _gf_vc_version LIMIT_COUNT 1)
    string(STRIP "${_gf_vc_version}" _gf_vc_version)
    set(_gf_vc_tools "${_gf_vs_root}/VC/Tools/MSVC/${_gf_vc_version}")
endif()
if(NOT EXISTS "${_gf_vc_tools}/include/vcruntime.h"
   OR NOT EXISTS "${_gf_vc_tools}/lib/${GUI_FORMS_WINDOWS_MACHINE}/libvcruntime.lib")
    message(FATAL_ERROR "No ${GUI_FORMS_WINDOWS_MACHINE} Visual C++ tools at ${_gf_vc_tools}")
endif()

# --- the Windows SDK -----------------------------------------------------------
if(DEFINED ENV{GUI_FORMS_WINDOWS_SDK_DIR})
    file(TO_CMAKE_PATH "$ENV{GUI_FORMS_WINDOWS_SDK_DIR}" _gf_sdk_root)
else()
    cmake_host_system_information(RESULT _gf_sdk_root QUERY WINDOWS_REGISTRY
        "HKLM/SOFTWARE/Microsoft/Microsoft SDKs/Windows/v10.0" VALUE InstallationFolder VIEW 32)
    file(TO_CMAKE_PATH "${_gf_sdk_root}" _gf_sdk_root)
endif()
string(REGEX REPLACE "/$" "" _gf_sdk_root "${_gf_sdk_root}")
if(DEFINED ENV{GUI_FORMS_WINDOWS_SDK_VERSION})
    set(_gf_sdk_version "$ENV{GUI_FORMS_WINDOWS_SDK_VERSION}")
else()
    cmake_host_system_information(RESULT _gf_sdk_product QUERY WINDOWS_REGISTRY
        "HKLM/SOFTWARE/Microsoft/Microsoft SDKs/Windows/v10.0" VALUE ProductVersion VIEW 32)
    # The registry gives three fields (10.0.28000); the directories carry four.
    set(_gf_sdk_version "${_gf_sdk_product}.0")
endif()
if(NOT EXISTS "${_gf_sdk_root}/Include/${_gf_sdk_version}/um/windows.h"
   OR NOT EXISTS "${_gf_sdk_root}/Lib/${_gf_sdk_version}/ucrt/${GUI_FORMS_WINDOWS_MACHINE}/ucrt.lib")
    message(FATAL_ERROR "No Windows SDK ${_gf_sdk_version} at ${_gf_sdk_root}")
endif()
set(GUI_FORMS_MSVC_TOOLS_DIR "${_gf_vc_tools}" CACHE PATH "Visual C++ tools (located by vswhere)" FORCE)
set(GUI_FORMS_WINDOWS_SDK_DIR "${_gf_sdk_root}" CACHE PATH "Windows SDK root (from the registry)" FORCE)
set(GUI_FORMS_WINDOWS_SDK_VERSION "${_gf_sdk_version}" CACHE STRING "Windows SDK version" FORCE)

# --- flags ---------------------------------------------------------------------
set(_gf_roots "-Xmicrosoft-visualc-tools-root \"${_gf_vc_tools}\" -Xmicrosoft-windows-sdk-root \"${_gf_sdk_root}\" -Xmicrosoft-windows-sdk-version ${_gf_sdk_version}")
set(CMAKE_C_FLAGS_INIT "${_gf_roots}")
set(CMAKE_CXX_FLAGS_INIT "${_gf_roots}")
# windows-arm64 keeps frame records: the arm64 ABI keeps the x29 chain for
# fast stack walks, but clang omits frame pointers there (it counts on the
# unwind data), and RtlCaptureStackBackTrace then returned only ntdll's
# RtlUserThreadStart (STXlib's images_tests on windows-11-arm, run
# 47604473048), so fail-fast traces showed no GUI.Forms frame. STXlib and
# template_harness's llvm-windows-arm64.cmake do the same.
if(_gf_windows_arch STREQUAL "arm64")
    string(APPEND CMAKE_C_FLAGS_INIT " -fno-omit-frame-pointer")
    string(APPEND CMAKE_CXX_FLAGS_INIT " -fno-omit-frame-pointer")
endif()
# Resource scripts: CMake preprocesses them with clang and compiles them
# with llvm-rc, passing the same flags to both, so the SDK's and the tools'
# include directories are given as -I, which both read.
set(_gf_sdk_include "${_gf_sdk_root}/Include/${_gf_sdk_version}")
set(CMAKE_RC_FLAGS_INIT "-I \"${_gf_sdk_include}/um\" -I \"${_gf_sdk_include}/shared\" -I \"${_gf_sdk_include}/ucrt\" -I \"${_gf_vc_tools}/include\"")
# CMake spells /MD and /MT for this driver as -D_DLL/-D_MT and
# --dependent-lib (CMAKE_MSVC_RUNTIME_LIBRARY, Platform/Windows-Clang.cmake).
# -rtlib=platform: the toolchain's compiler-rt builtins are MinGW's (built
# with the stack protector against MinGW's CRT), so none is named here.
set(GUI_FORMS_MSVC_VCRUNTIME "DLL" CACHE STRING "vcruntime form: DLL or STATIC (cmake/llvm-windows-msvc.cmake)")
set(_gf_link "-rtlib=platform ${_gf_roots}${_gf_lld_driver_flags}")
if(GUI_FORMS_MSVC_VCRUNTIME STREQUAL "STATIC")
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded" CACHE STRING "The static Microsoft runtime objects" FORCE)
    string(APPEND _gf_link " -Xlinker /NODEFAULTLIB:libucrt.lib -Xlinker /DEFAULTLIB:ucrt.lib")
    set(_gf_static_cxx ON)
elseif(GUI_FORMS_MSVC_VCRUNTIME STREQUAL "DLL")
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreadedDLL" CACHE STRING "The DLL Microsoft runtime" FORCE)
    set(_gf_static_cxx OFF)
else()
    message(FATAL_ERROR "GUI_FORMS_MSVC_VCRUNTIME is DLL or STATIC, not ${GUI_FORMS_MSVC_VCRUNTIME}")
endif()
# The C++ library. GUI_FORMS_LIBCXX_PREFIX (cache or environment) names an
# install of LLVM's libc++ 23 built static for this target with
# LIBCXX_CXX_ABI=vcruntime (Stage 0: its std::exception, type_info and
# operator new come from vcruntime and the startup objects); its headers
# replace the tools' STL headers (-nostdinc++ keeps the tools' include
# directory, which also holds vcruntime's own headers) and its archives come
# last on every C++ link. Without it the build uses Microsoft's STL, marked
# temporary (GUI_FORMS_TEMPORARY_MSVC_STL).
if(NOT GUI_FORMS_LIBCXX_PREFIX AND DEFINED ENV{GUI_FORMS_LIBCXX_PREFIX})
    file(TO_CMAKE_PATH "$ENV{GUI_FORMS_LIBCXX_PREFIX}" GUI_FORMS_LIBCXX_PREFIX)
endif()
set(GUI_FORMS_LIBCXX_PREFIX "${GUI_FORMS_LIBCXX_PREFIX}" CACHE PATH "libc++ 23 for ${GUI_FORMS_WINDOWS_TARGET} (static, vcruntime ABI)")
if(GUI_FORMS_LIBCXX_PREFIX)
    if(NOT EXISTS "${GUI_FORMS_LIBCXX_PREFIX}/include/c++/v1/__config_site"
       OR NOT EXISTS "${GUI_FORMS_LIBCXX_PREFIX}/lib/libc++.lib")
        message(FATAL_ERROR "No static libc++ for this target at ${GUI_FORMS_LIBCXX_PREFIX}")
    endif()
    string(APPEND CMAKE_CXX_FLAGS_INIT " -nostdinc++ -isystem \"${GUI_FORMS_LIBCXX_PREFIX}/include/c++/v1\"")
    # libc++ is built with UCRT's ISO wide printf specifiers, and the UCRT
    # headers record the choice as a /FAILIFMISMATCH directive in every
    # object that includes them, C as well as C++.
    string(APPEND CMAKE_C_FLAGS_INIT " -D_CRT_STDIO_ISO_WIDE_SPECIFIERS")
    # The archives are named on the link by path, so libc++'s automatic
    # "#pragma comment(lib, \"libc++.lib\")" (its __config) is turned off.
    string(APPEND CMAKE_CXX_FLAGS_INIT " -D_CRT_STDIO_ISO_WIDE_SPECIFIERS -D_LIBCPP_NO_AUTO_LINK")
    # Stage 0: libc++'s std::exception_ptr on the vcruntime ABI calls
    # Microsoft's __ExceptionPtr* functions, which only the STL's runtime
    # exports (msvcp140.dll, or libcpmt for STATIC); the linker takes them
    # from there when a program keeps exception_ptr (the EH runtime study,
    # section 4.2). Stage 2's own runtime replaces them.
    if(GUI_FORMS_MSVC_VCRUNTIME STREQUAL "STATIC")
        string(APPEND _gf_link " -Xlinker /DEFAULTLIB:libcpmt.lib")
    else()
        string(APPEND _gf_link " -Xlinker /DEFAULTLIB:msvcprt.lib")
    endif()
    # The platform module replaces CMAKE_CXX_STANDARD_LIBRARIES_INIT with
    # its Windows system libraries (Platform/Windows-Clang.cmake), so the
    # cache value is given here: the archives, then those same libraries.
    set(CMAKE_CXX_STANDARD_LIBRARIES
        "\"${GUI_FORMS_LIBCXX_PREFIX}/lib/libc++.lib\" \"${GUI_FORMS_LIBCXX_PREFIX}/lib/libc++experimental.lib\" -lkernel32 -luser32 -lgdi32 -lwinspool -lshell32 -lole32 -loleaut32 -luuid -lcomdlg32 -ladvapi32 -loldnames"
        CACHE STRING "libc++ and the Windows system libraries (cmake/llvm-windows-msvc.cmake)" FORCE)
    set(_gf_static_cxx ON)
    set(_gf_temporary_stl OFF)
else()
    set(_gf_temporary_stl ON)
endif()
# The startup objects and the C++ exception runtime (the EH runtime study's
# stages, projects desks/coordinator/MSVC_ABI_EH_RUNTIME_STUDY.md, section 6).
# - GUI_FORMS_MSVC_STARTUP=VCRUNTIME (Stage 0): Microsoft's startup objects
#   from msvcrt.lib (or libcmt.lib for STATIC), as the driver names them.
# - GUI_FORMS_MSVC_STARTUP=STXLIB (Stage 1): STXlib's startup shim
#   (src/hosted/windows_msvc_startup), installed at
#   GUI_FORMS_MSVC_STARTUP_PREFIX: entry points, initializer tables, TLS,
#   thread-safe statics, the cookie, the load configuration, __chkstk and
#   atexit over the UCRT's documented exports. Microsoft's startup
#   libraries are refused with /NODEFAULTLIB; the UCRT's import library is
#   named instead. With a vcruntime-mode libc++ the shim's operator new and
#   delete archive is linked too.
# - GUI_FORMS_MSVC_EH_RUNTIME=VCRUNTIME (Stages 0 and 1): the exception
#   runtime, RTTI, terminate and the string group from vcruntime140.dll.
# - GUI_FORMS_MSVC_EH_RUNTIME=STXLIB (Stage 2): STXlib's own runtime, the
#   archives listed in GUI_FORMS_MSVC_EH_RUNTIME_LIBRARIES; vcruntime and
#   the STL's runtime are refused, and libc++ must be built with
#   _LIBCPP_NO_VCRUNTIME so that it owns std::exception, type_info and
#   operator new. Requires the STXLIB startup.
set(GUI_FORMS_MSVC_STARTUP "VCRUNTIME" CACHE STRING "Startup objects: VCRUNTIME (Microsoft's) or STXLIB (cmake/llvm-windows-msvc.cmake)")
set(GUI_FORMS_MSVC_STARTUP_PREFIX "" CACHE PATH "STXlib's MSVC-target startup shim install (GUI_FORMS_MSVC_STARTUP=STXLIB)")
set(GUI_FORMS_MSVC_EH_RUNTIME "VCRUNTIME" CACHE STRING "C++ exception runtime: VCRUNTIME or STXLIB (cmake/llvm-windows-msvc.cmake)")
set(GUI_FORMS_MSVC_EH_RUNTIME_LIBRARIES "" CACHE STRING "STXlib's MSVC-target exception runtime archives (GUI_FORMS_MSVC_EH_RUNTIME=STXLIB)")
set(_gf_runtime_libraries "")
if(GUI_FORMS_MSVC_STARTUP STREQUAL "STXLIB")
    if(NOT GUI_FORMS_MSVC_VCRUNTIME STREQUAL "DLL")
        message(FATAL_ERROR "GUI_FORMS_MSVC_STARTUP=STXLIB links the UCRT as a DLL: set GUI_FORMS_MSVC_VCRUNTIME=DLL")
    endif()
    if(NOT EXISTS "${GUI_FORMS_MSVC_STARTUP_PREFIX}/lib/stx_msvc_startup.lib")
        message(FATAL_ERROR "No STXlib startup shim at ${GUI_FORMS_MSVC_STARTUP_PREFIX} (lib/stx_msvc_startup.lib)")
    endif()
    string(APPEND _gf_link " -Xlinker /NODEFAULTLIB:msvcrt.lib -Xlinker /NODEFAULTLIB:libcmt.lib -Xlinker /NODEFAULTLIB:msvcrtd.lib -Xlinker /NODEFAULTLIB:libcmtd.lib")
    string(APPEND _gf_runtime_libraries " \"${GUI_FORMS_MSVC_STARTUP_PREFIX}/lib/stx_msvc_startup.lib\"")
    set(_gf_libcxx_vcruntime ON)
    if(GUI_FORMS_LIBCXX_PREFIX)
        file(STRINGS "${GUI_FORMS_LIBCXX_PREFIX}/include/c++/v1/__config_site" _gf_no_vcruntime REGEX "^#define _LIBCPP_NO_VCRUNTIME")
        if(_gf_no_vcruntime)
            set(_gf_libcxx_vcruntime OFF)
        endif()
    endif()
    if(_gf_libcxx_vcruntime)
        string(APPEND _gf_runtime_libraries " \"${GUI_FORMS_MSVC_STARTUP_PREFIX}/lib/stx_msvc_startup_vcruntime_mode.lib\"")
    endif()
    if(GUI_FORMS_MSVC_EH_RUNTIME STREQUAL "STXLIB")
        if(_gf_libcxx_vcruntime)
            message(FATAL_ERROR "GUI_FORMS_MSVC_EH_RUNTIME=STXLIB needs a libc++ built with _LIBCPP_NO_VCRUNTIME")
        endif()
        if(GUI_FORMS_MSVC_EH_RUNTIME_LIBRARIES STREQUAL "")
            message(FATAL_ERROR "GUI_FORMS_MSVC_EH_RUNTIME=STXLIB needs GUI_FORMS_MSVC_EH_RUNTIME_LIBRARIES")
        endif()
        string(APPEND _gf_link " -Xlinker /NODEFAULTLIB:vcruntime.lib -Xlinker /NODEFAULTLIB:libvcruntime.lib -Xlinker /NODEFAULTLIB:msvcprt.lib -Xlinker /NODEFAULTLIB:libcpmt.lib")
        string(REPLACE " -Xlinker /DEFAULTLIB:msvcprt.lib" "" _gf_link "${_gf_link}")
        foreach(_gf_eh_library IN LISTS GUI_FORMS_MSVC_EH_RUNTIME_LIBRARIES)
            string(APPEND _gf_runtime_libraries " \"${_gf_eh_library}\"")
        endforeach()
    elseif(GUI_FORMS_MSVC_EH_RUNTIME STREQUAL "VCRUNTIME")
        string(APPEND _gf_runtime_libraries " vcruntime.lib")
    else()
        message(FATAL_ERROR "GUI_FORMS_MSVC_EH_RUNTIME is VCRUNTIME or STXLIB, not ${GUI_FORMS_MSVC_EH_RUNTIME}")
    endif()
    string(APPEND _gf_runtime_libraries " ucrt.lib")
    if(GUI_FORMS_LIBCXX_PREFIX)
        set(CMAKE_CXX_STANDARD_LIBRARIES "${CMAKE_CXX_STANDARD_LIBRARIES}${_gf_runtime_libraries}"
            CACHE STRING "libc++, the runtime and the Windows system libraries (cmake/llvm-windows-msvc.cmake)" FORCE)
    endif()
    set(CMAKE_C_STANDARD_LIBRARIES "-lkernel32 -luser32 -lgdi32 -lwinspool -lshell32 -lole32 -loleaut32 -luuid -lcomdlg32 -ladvapi32 -loldnames${_gf_runtime_libraries}"
        CACHE STRING "The runtime and the Windows system libraries (cmake/llvm-windows-msvc.cmake)" FORCE)
elseif(NOT GUI_FORMS_MSVC_STARTUP STREQUAL "VCRUNTIME")
    message(FATAL_ERROR "GUI_FORMS_MSVC_STARTUP is VCRUNTIME or STXLIB, not ${GUI_FORMS_MSVC_STARTUP}")
elseif(GUI_FORMS_MSVC_EH_RUNTIME STREQUAL "STXLIB")
    message(FATAL_ERROR "GUI_FORMS_MSVC_EH_RUNTIME=STXLIB needs GUI_FORMS_MSVC_STARTUP=STXLIB")
endif()
set(CMAKE_EXE_LINKER_FLAGS_INIT "${_gf_link}")
set(CMAKE_SHARED_LINKER_FLAGS_INIT "${_gf_link}")
set(CMAKE_MODULE_LINKER_FLAGS_INIT "${_gf_link}")
set(GUI_FORMS_STATIC_CXX_RUNTIME ${_gf_static_cxx} CACHE BOOL "The C++ library is linked statically (cmake/llvm-windows-msvc.cmake)" FORCE)
set(GUI_FORMS_TEMPORARY_MSVC_STL ${_gf_temporary_stl} CACHE BOOL "Temporary: Microsoft's STL until libc++ is built for this target" FORCE)

set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
