# Pass to the provider AND consumer: -DCMAKE_TOOLCHAIN_FILE=.../llvm.cmake.
# CC/CXX names intentionally match ccache's content-checked compiler identity.
find_program(_gf_clang NAMES clang REQUIRED)
find_program(_gf_clangxx NAMES clang++ REQUIRED)
set(CMAKE_C_COMPILER "${_gf_clang}" CACHE FILEPATH "LLVM C driver")
set(CMAKE_CXX_COMPILER "${_gf_clangxx}" CACHE FILEPATH "LLVM C++ driver")
set(CMAKE_OBJCXX_COMPILER "${_gf_clangxx}" CACHE FILEPATH "LLVM Objective-C++ driver")

# The linker is LLVM's lld from the compiler's own release, as on Windows
# (lld-link, cmake/llvm-windows-msvc.cmake; owner, 2026-11-29: "lets pin
# lld"): ld64.lld on macOS, ld.lld on Linux. It is named by path, never
# looked up on PATH: -fuse-ld=lld tells the driver the linker is lld (on
# macOS the driver then passes -platform_version with the deployment target
# and the SDK version), and --ld-path names the program and takes precedence
# over any -fuse-ld a later flag adds. The program keeps its own name
# (ld64.lld, ld.lld), never its link target, since lld picks its flavour by
# that name. CMAKE_LINKER_TYPE (CMake 3.29 and later) says LLD too.
# llvm-check-linker.cmake, run after project() (CMAKE_PROJECT_INCLUDE,
# below, and GUI.Forms' CMakeLists.txt), refuses a configure whose links
# would run any other linker.
#
# On Linux, ld.lld is looked for beside clang, also through clang's symbolic
# link (the pinned release archive's ld.lld in /usr/lib/llvm-23/bin, Alpine's lld23 in
# /usr/lib/llvm23/bin); GUI_FORMS_LLD (cache or environment) names another,
# whose release must be clang's, and so does the harness's HARNESS_LLD in the
# environment when GUI_FORMS_LLD is not given (the harness's toolchain file
# reads that name).
#
# On macOS it is the patched ld64.lld template_harness pins in
# harness/toolchain.lock (LLVM 23.1.7 with llvm/llvm-project PR #225055,
# against duplicate __unwind_info entries that abort exceptions;
# template_harness docs/patched-linker.md), never Homebrew's lld@23. The
# harness's pinned_lld.py downloads it once from its public release, checks
# its SHA-256 and caches it; any failure stops the configure. It is found
# beside this file in an installed SDK (pinned_lld/, copied from the harness
# at install), else in the template_harness checkout beside this one
# (<workspace>/template_harness, as tools/harness_link.py finds it).
# This is the default on every macOS configure and needs no environment
# variable (the pinned release is lld-23.1.7-gf1, whose --version prints
# "gf1 LLD 23.1.7": the release check below reads the "LLD <release>" after
# any vendor). GUI_FORMS_LLD and HARNESS_LLD in the environment are refused
# on macOS, so a stale setting cannot look as if it chose the linker; a
# GUI_FORMS_LLD in the cache is replaced by the pinned path. A local build
# goes in GUI_FORMS_LLD_OVERRIDE or HARNESS_LLD_OVERRIDE (cache or
# environment) and must match the pin, unless HARNESS_LLD_UNPINNED=1, which
# accepts it with a warning.
#
# Link maps: lld-link's /lldmap on Windows (GUI_FORMS_LINK_MAP,
# cmake/llvm-windows-msvc-own.cmake); here the same evidence is
# -Wl,-Map=<file> for ld.lld and -Wl,-map,<file> for ld64.lld.
# What the build is for decides the linker, the SDK and the runtime: the
# target a cross toolchain file named before including this one, else the host.
if(CMAKE_SYSTEM_NAME)
    set(_gf_target_system "${CMAKE_SYSTEM_NAME}")
else()
    set(_gf_target_system "${CMAKE_HOST_SYSTEM_NAME}")
endif()
if(_gf_target_system STREQUAL "Darwin")
    set(_gf_lld_name ld64.lld)
else()
    set(_gf_lld_name ld.lld)
endif()
get_property(_gf_in_try_compile GLOBAL PROPERTY IN_TRY_COMPILE)
if(_gf_target_system STREQUAL "Darwin" AND NOT _gf_in_try_compile)
    foreach(_gf_lld_variable GUI_FORMS_LLD HARNESS_LLD)
        if(DEFINED ENV{${_gf_lld_variable}})
            message(FATAL_ERROR "${_gf_lld_variable} is set in the environment ($ENV{${_gf_lld_variable}}); macOS "
                                "links run the pinned, patched ld64.lld by default, with no variable (template_harness "
                                "docs/patched-linker.md). Unset it, or set GUI_FORMS_LLD_OVERRIDE to a local build "
                                "of the pinned linker")
        endif()
    endforeach()
    set(_gf_pinned_lld_tool "${CMAKE_CURRENT_LIST_DIR}/pinned_lld/pinned_lld.py")
    set(_gf_pinned_lld_cache "")
    if(NOT EXISTS "${_gf_pinned_lld_tool}")
        cmake_path(GET CMAKE_CURRENT_LIST_DIR PARENT_PATH _gf_checkout)
        cmake_path(GET _gf_checkout PARENT_PATH _gf_workspace)
        set(_gf_pinned_lld_tool "${_gf_workspace}/template_harness/harness/pinned_lld.py")
    elseif(NOT DEFINED ENV{HARNESS_TOOLCHAIN_CACHE})
        # An installed SDK keeps nothing under its own prefix: the download
        # is cached in the build tree.
        set(_gf_pinned_lld_cache --cache "${CMAKE_BINARY_DIR}/.toolchain")
    endif()
    if(NOT EXISTS "${_gf_pinned_lld_tool}")
        message(FATAL_ERROR "GUI.Forms links macOS programs with the patched ld64.lld template_harness pins, "
                            "and found no harness/pinned_lld.py to provide it: put template_harness beside this "
                            "checkout at a commit with it (649870b9 or later; `python3 template_harness/harness/"
                            "lock.py --lock gui_forms/harness.lock checkout template_harness`)")
    endif()
    # GUI.Forms' name first, then the harness's; the cache before the
    # environment. pinned_lld.py also reads HARNESS_LLD_OVERRIDE itself.
    set(_gf_lld_override "")
    foreach(_gf_lld_variable GUI_FORMS_LLD_OVERRIDE HARNESS_LLD_OVERRIDE)
        if(NOT _gf_lld_override AND ${_gf_lld_variable})
            set(_gf_lld_override "${${_gf_lld_variable}}")
        elseif(NOT _gf_lld_override AND DEFINED ENV{${_gf_lld_variable}})
            set(_gf_lld_override "$ENV{${_gf_lld_variable}}")
        endif()
    endforeach()
    set(_gf_pinned_lld_command "${_gf_pinned_lld_tool}" path ${_gf_pinned_lld_cache})
    if(_gf_lld_override)
        list(APPEND _gf_pinned_lld_command --override "${_gf_lld_override}")
    endif()
    find_program(_gf_python NAMES python3 python REQUIRED)
    execute_process(COMMAND "${_gf_python}" ${_gf_pinned_lld_command} RESULT_VARIABLE _gf_pinned_lld_result
                    OUTPUT_VARIABLE _gf_pinned_lld_path ERROR_VARIABLE _gf_pinned_lld_errors
                    OUTPUT_STRIP_TRAILING_WHITESPACE)
    string(STRIP "${_gf_pinned_lld_errors}" _gf_pinned_lld_errors)
    if(NOT _gf_pinned_lld_result EQUAL 0 OR NOT _gf_pinned_lld_path)
        message(FATAL_ERROR "GUI.Forms links macOS programs with the patched ld64.lld template_harness pins, and "
                            "could not provide it (${_gf_pinned_lld_tool}): ${_gf_pinned_lld_errors}")
    endif()
    if(_gf_pinned_lld_errors)
        message(WARNING "${_gf_pinned_lld_errors}")
    endif()
    file(TO_CMAKE_PATH "${_gf_pinned_lld_path}" GUI_FORMS_LLD)
elseif(NOT GUI_FORMS_LLD AND DEFINED ENV{GUI_FORMS_LLD})
    file(TO_CMAKE_PATH "$ENV{GUI_FORMS_LLD}" GUI_FORMS_LLD)
elseif(NOT GUI_FORMS_LLD AND NOT _gf_target_system STREQUAL "Darwin" AND DEFINED ENV{HARNESS_LLD})
    file(TO_CMAKE_PATH "$ENV{HARNESS_LLD}" GUI_FORMS_LLD)
endif()
if(NOT GUI_FORMS_LLD)
    get_filename_component(_gf_llvm_bin "${_gf_clang}" DIRECTORY)
    file(REAL_PATH "${_gf_clang}" _gf_clang_real)
    get_filename_component(_gf_llvm_bin_real "${_gf_clang_real}" DIRECTORY)
    find_program(_gf_lld_found NAMES ${_gf_lld_name} HINTS "${_gf_llvm_bin}" "${_gf_llvm_bin_real}" NO_DEFAULT_PATH
                 NO_CACHE)
    if(NOT _gf_lld_found)
        message(FATAL_ERROR "No ${_gf_lld_name} beside ${_gf_clang}: GUI.Forms links with lld from the compiler's "
                            "LLVM release (Linux: ld.lld in the release archive template_harness linux_llvm.py installs; Alpine: lld23), or set "
                            "GUI_FORMS_LLD to it")
    endif()
    get_filename_component(GUI_FORMS_LLD "${_gf_lld_found}" ABSOLUTE)
endif()
get_filename_component(_gf_lld_given_name "${GUI_FORMS_LLD}" NAME)
if(NOT _gf_lld_given_name STREQUAL _gf_lld_name)
    message(FATAL_ERROR "GUI_FORMS_LLD is ${GUI_FORMS_LLD}; on this host the linker is lld's ${_gf_lld_name}")
endif()
# The release check runs once per configure, not in each try_compile, which
# receives GUI_FORMS_LLD already checked (CMAKE_TRY_COMPILE_PLATFORM_VARIABLES).
if(NOT _gf_in_try_compile)
    execute_process(COMMAND "${_gf_clang}" --version OUTPUT_VARIABLE _gf_clang_version_text
                    ERROR_QUIET COMMAND_ERROR_IS_FATAL ANY)
    string(REGEX MATCH "clang version ([0-9]+\\.[0-9]+\\.[0-9]+)" _gf_matched "${_gf_clang_version_text}")
    set(_gf_clang_release "${CMAKE_MATCH_1}")
    execute_process(COMMAND "${GUI_FORMS_LLD}" --version OUTPUT_VARIABLE _gf_lld_version_text
                    ERROR_VARIABLE _gf_lld_version_error RESULT_VARIABLE _gf_lld_version_result)
    string(REGEX MATCH "LLD ([0-9]+\\.[0-9]+\\.[0-9]+)" _gf_matched "${_gf_lld_version_text}")
    set(_gf_lld_release "${CMAKE_MATCH_1}")
    if(NOT _gf_lld_version_result EQUAL 0 OR NOT _gf_lld_release OR NOT _gf_lld_release STREQUAL _gf_clang_release)
        message(FATAL_ERROR "${GUI_FORMS_LLD} is LLD '${_gf_lld_release}', not the compiler's release "
                            "'${_gf_clang_release}' (${_gf_clang}): GUI.Forms links with lld from the compiler's "
                            "own LLVM release. ${_gf_lld_version_text}${_gf_lld_version_error}")
    endif()
endif()
set(GUI_FORMS_LLD "${GUI_FORMS_LLD}" CACHE FILEPATH "lld of the compiler's LLVM release (cmake/llvm.cmake)" FORCE)
set(CMAKE_LINKER "${GUI_FORMS_LLD}" CACHE FILEPATH "LLVM linker (cmake/llvm.cmake)" FORCE)
# CMAKE_LINKER_TYPE LLD, except for a FreeBSD target where this CMake has no
# Platform/FreeBSD-Clang-C.cmake (CMake before 4): there Clang takes the GNU
# platform files, LINKER_TYPE LLD is unknown, and the first try_compile
# refuses it. The -fuse-ld and --ld-path flags below choose lld either way.
set(_gf_linker_type_known TRUE)
if(CMAKE_SYSTEM_NAME STREQUAL "FreeBSD" AND NOT EXISTS "${CMAKE_ROOT}/Modules/Platform/FreeBSD-Clang-C.cmake")
    set(_gf_linker_type_known FALSE)
endif()
if(CMAKE_VERSION VERSION_GREATER_EQUAL 3.29 AND _gf_linker_type_known)
    set(CMAKE_LINKER_TYPE LLD)
endif()
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES GUI_FORMS_LLD)
set(_gf_use_lld "-fuse-ld=lld \"--ld-path=${GUI_FORMS_LLD}\"")
if(NOT DEFINED CMAKE_PROJECT_INCLUDE)
    set(CMAKE_PROJECT_INCLUDE "${CMAKE_CURRENT_LIST_DIR}/llvm-check-linker.cmake")
endif()

if(_gf_target_system STREQUAL "Darwin")
    # The macOS SDK is pinned to 15 (owner ruling, 2026-12-04): the newest SDK
    # (26 on a current Xcode) gives programs the macOS 26 window design. The
    # rule is template_harness's, not a copy of it: its
    # harness/cmake/llvm-macos-sdk.cmake takes the newest MacOSX15.x.sdk in
    # the Command Line Tools' SDKs folder or the selected Xcode's (xcode-select
    # -p, which DEVELOPER_DIR overrides) and stops when there is none, never
    # falling back. HARNESS_MACOS_SDK (cache or environment) names another SDK
    # folder deliberately. The module is found as pinned_lld.py is: beside this
    # file in an installed SDK (harness/, copied at install), else in the
    # template_harness checkout beside this one. The minimum OS stays 14.0.
    set(_gf_sdk_module "${CMAKE_CURRENT_LIST_DIR}/harness/llvm-macos-sdk.cmake")
    if(NOT EXISTS "${_gf_sdk_module}")
        cmake_path(GET CMAKE_CURRENT_LIST_DIR PARENT_PATH _gf_sdk_checkout)
        cmake_path(GET _gf_sdk_checkout PARENT_PATH _gf_sdk_workspace)
        set(_gf_sdk_module "${_gf_sdk_workspace}/template_harness/harness/cmake/llvm-macos-sdk.cmake")
    endif()
    if(NOT EXISTS "${_gf_sdk_module}")
        message(FATAL_ERROR "GUI.Forms builds macOS against the macOS 15 SDK by template_harness's rule and found no "
                            "harness/cmake/llvm-macos-sdk.cmake: put template_harness beside this checkout at a "
                            "commit with it (`python3 template_harness/harness/lock.py --lock gui_forms/harness.lock "
                            "checkout template_harness`)")
    endif()
    set(_gf_sdk_override "${HARNESS_MACOS_SDK}")
    if(NOT _gf_sdk_override AND DEFINED ENV{HARNESS_MACOS_SDK})
        set(_gf_sdk_override "$ENV{HARNESS_MACOS_SDK}")
    endif()
    set(_gf_sdk_folders "/Library/Developer/CommandLineTools/SDKs")
    execute_process(COMMAND xcode-select -p OUTPUT_VARIABLE _gf_developer
                    OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET RESULT_VARIABLE _gf_developer_status)
    if(_gf_developer_status EQUAL 0 AND _gf_developer)
        list(APPEND _gf_sdk_folders "${_gf_developer}/Platforms/MacOSX.platform/Developer/SDKs")
    endif()
    include("${_gf_sdk_module}")
    harness_macos_sdk(_gf_sdk "${_gf_sdk_override}" ${_gf_sdk_folders})
    # The harness's pin also drops, from a build tree configured against
    # another SDK, that SDK's cached library and framework paths (AppKit,
    # CoreText, OpenGL, liblzma), so they are looked up again. A harness
    # locked before it had the pin sets the sysroot alone.
    if(COMMAND harness_macos_sdk_pin)
        harness_macos_sdk_pin("${_gf_sdk}" "macOS SDK (cmake/llvm.cmake: macOS 15 unless HARNESS_MACOS_SDK)")
    else()
        set(CMAKE_OSX_SYSROOT "${_gf_sdk}" CACHE PATH
            "macOS SDK (cmake/llvm.cmake: macOS 15 unless HARNESS_MACOS_SDK)" FORCE)
    endif()
    list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES HARNESS_MACOS_SDK)
    set(CMAKE_OSX_ARCHITECTURES arm64 CACHE STRING "Supported Apple architecture")
    set(CMAKE_OSX_DEPLOYMENT_TARGET 14.0 CACHE STRING "Minimum supported macOS")
    if(NOT DEFINED ENV{GUI_FORMS_LLVM_RUNTIME})
        message(FATAL_ERROR "Set GUI_FORMS_LLVM_RUNTIME to the LLVM 23.1.7 macOS 14 runtime prefix")
    endif()
    file(TO_CMAKE_PATH "$ENV{GUI_FORMS_LLVM_RUNTIME}" _gf_runtime)
    # No -stdlib=libc++ when compiling: -nostdinc++ and the runtime's -isystem
    # choose the headers, so clang reported -stdlib unused on every compile
    # (1325 warnings a Linux build); the link flags keep it.
    set(_gf_cxx "-nostdinc++ -isystem \"${_gf_runtime}/include/c++/v1\"")
    # STXlib's exception runtime stops an exception that reaches a function
    # without an unwind record, and clang leaves them out of code that cannot
    # throw on Apple (elsewhere they are the default).
    set(CMAKE_C_FLAGS_INIT "-funwind-tables")
    string(APPEND _gf_cxx " -funwind-tables")
    set(CMAKE_CXX_FLAGS_INIT "${_gf_cxx}")
    # Clang decides which Objective-C message stubs to emit from the linker's
    # version, which it probes from the system ld (Xcode's ld-prime) because a
    # compile never names the linker. Xcode 26's ld (1266 and later) turns on
    # class-method stubs, objc_msgSendClass$<selector>$<class>, which ld64.lld
    # 23.1.7 does not synthesize: every class message (+[NSString ...]) is then
    # undefined at the link. The Objective-C languages turn them off; the
    # selector stubs (objc_msgSend$<selector>), which lld synthesizes, stay.
    # Not on C or C++ compiles, where clang reports the option unused.
    set(CMAKE_OBJC_FLAGS_INIT "-funwind-tables -fno-objc-msgsend-class-selector-stubs")
    set(CMAKE_OBJCXX_FLAGS_INIT "${_gf_cxx} -fno-objc-msgsend-class-selector-stubs")
    # A program is one module (owner decision, 2026-11-15): it links the
    # runtime's libc++, libc++abi and libunwind archives statically, as on
    # Linux and Windows, when the runtime tree carries them (template_harness's
    # build_macos_runtimes.py builds them hermetic, claude/macos-static-libcxx).
    # A runtime tree with dylibs only is linked as before, through the dylibs
    # and the rpath; GUI_FORMS_STATIC_CXX_RUNTIME says which, for the checks
    # that refuse a shared C++ runtime.
    #
    # ld64.lld writes the ad-hoc code signature arm64 macOS requires of every
    # executable and dylib by default; -adhoc_codesign says so explicitly.
    # Apple's linker did the same; the packaging step re-signs what it ships.
    if(EXISTS "${_gf_runtime}/lib/libc++.a" AND EXISTS "${_gf_runtime}/lib/libc++abi.a"
       AND EXISTS "${_gf_runtime}/lib/libunwind.a")
        set(_gf_link "${_gf_use_lld} -Wl,-adhoc_codesign -nostdlib++")
        set(CMAKE_CXX_STANDARD_LIBRARIES_INIT
            "\"${_gf_runtime}/lib/libc++.a\" \"${_gf_runtime}/lib/libc++abi.a\" \"${_gf_runtime}/lib/libunwind.a\"")
        set(CMAKE_OBJCXX_STANDARD_LIBRARIES_INIT "${CMAKE_CXX_STANDARD_LIBRARIES_INIT}")
        set(GUI_FORMS_STATIC_CXX_RUNTIME ON CACHE BOOL "The C++ runtime is linked statically (cmake/llvm.cmake)" FORCE)
    else()
        set(_gf_link "${_gf_use_lld} -Wl,-adhoc_codesign -L\"${_gf_runtime}/lib\" -Wl,-rpath,\"${_gf_runtime}/lib\" -lunwind")
        set(GUI_FORMS_STATIC_CXX_RUNTIME OFF CACHE BOOL "The C++ runtime is linked statically (cmake/llvm.cmake)" FORCE)
    endif()
    set(CMAKE_EXE_LINKER_FLAGS_INIT "${_gf_link}")
    set(CMAKE_SHARED_LINKER_FLAGS_INIT "${_gf_link}")
    set(CMAKE_MODULE_LINKER_FLAGS_INIT "${_gf_link}")
elseif(CMAKE_SYSTEM_NAME STREQUAL "Haiku")
    # A Haiku target (cmake/llvm-haiku.cmake): Haiku's libstdc++, shared, the
    # C++ runtime the Application Kit is built against; no GUI_FORMS_LLVM_RUNTIME
    # is read. libc++ 23 has no Haiku port (no thread API or ctype table for
    # it), and libbe's classes, which the host derives from, are libstdc++'s.
    set(_gf_link "${_gf_use_lld}")
    # Haiku links every program as a shared object (clang's Haiku driver
    # passes -shared for an executable), so every object, an executable's
    # too, is compiled -fPIC (and a position-independent target's -fPIE is
    # -fPIC there: template_harness harness/cmake/llvm-haiku-rules.cmake).
    set(CMAKE_C_FLAGS_INIT "-fPIC")
    set(CMAKE_CXX_FLAGS_INIT "-fPIC -stdlib=libstdc++")
    set(CMAKE_EXE_LINKER_FLAGS_INIT "${_gf_link}")
    set(CMAKE_SHARED_LINKER_FLAGS_INIT "${_gf_link}")
    set(CMAKE_MODULE_LINKER_FLAGS_INIT "${_gf_link}")
    set(GUI_FORMS_STATIC_CXX_RUNTIME OFF CACHE BOOL "The C++ runtime is linked statically (cmake/llvm.cmake)" FORCE)
elseif(_gf_target_system STREQUAL "Linux" OR _gf_target_system STREQUAL "FreeBSD")
    # Linux builds against LLVM's libc++ 23 and libc++abi, as macOS and
    # Windows do (owner decision, 2026-11-15), and links them statically,
    # with LLVM's unwinder: a shipped program depends on no C++ runtime
    # library (2026-11-15). The runtime is the harness's own on every Linux,
    # glibc or musl: template_harness's build_linux_runtimes.py builds
    # libc++, libc++abi and libunwind from the pinned LLVM 23.1.7 as
    # position-independent, hermetic static archives into the prefix named by
    # GUI_FORMS_LLVM_RUNTIME (.build/toolchain/llvm-23.1.7-linux-<arch>-<libc>).
    # Position independence lets gui_forms_abi, a shared library, carry it
    # (Alpine's own libc++abi.a is not PIC); hidden visibility keeps it from
    # exporting the runtime's symbols. A distribution's archives are refused:
    # its packages are only the bootstrap compiler.
    #
    # -nostdinc++ and -isystem select the runtime's configured headers;
    # -nostdlib++ drops the driver's own -lc++ (and the -lm it adds for C++),
    # and the archives come last on every C++ link line through
    # CMAKE_CXX_STANDARD_LIBRARIES, after the objects that need them. musl's
    # clang uses compiler-rt, so the link names it, and -unwindlib=none keeps
    # the driver from adding a shared libunwind beside the archive; musl is
    # recognised by its dynamic loader.
    if(NOT DEFINED ENV{GUI_FORMS_LLVM_RUNTIME})
        message(FATAL_ERROR "Set GUI_FORMS_LLVM_RUNTIME to the LLVM 23.1.7 Linux runtime prefix "
                            "(template_harness/harness/build_linux_runtimes.py)")
    endif()
    file(TO_CMAKE_PATH "$ENV{GUI_FORMS_LLVM_RUNTIME}" _gf_runtime)
    foreach(_gf_required IN ITEMS lib/libc++.a lib/libc++abi.a lib/libunwind.a include/c++/v1/__config_site
                                  runtime-manifest.json)
        if(NOT EXISTS "${_gf_runtime}/${_gf_required}")
            message(FATAL_ERROR "GUI_FORMS_LLVM_RUNTIME (${_gf_runtime}) lacks ${_gf_required}; build it with "
                                "template_harness/harness/build_linux_runtimes.py")
        endif()
    endforeach()
    # No -stdlib=libc++ when compiling: -nostdinc++ and the runtime's -isystem
    # choose the headers, so clang reported -stdlib unused on every compile
    # (1325 warnings a Linux build); the link flags keep it.
    set(_gf_cxx "-nostdinc++ -isystem \"${_gf_runtime}/include/c++/v1\"")
    set(_gf_link "${_gf_use_lld} -stdlib=libc++ -nostdlib++")
    # musl is looked for where the target's C library is: the host's root, or the
    # sysroot. A FreeBSD target (cmake/llvm-freebsd.cmake) never reads the probe; its
    # runtime must be one built for FreeBSD.
    set(_gf_musl_loader "")
    if(CMAKE_SYSTEM_NAME STREQUAL "FreeBSD")
        file(READ "${_gf_runtime}/runtime-manifest.json" _gf_runtime_manifest)
        if(NOT _gf_runtime_manifest MATCHES "freebsd")
            message(FATAL_ERROR "GUI_FORMS_LLVM_RUNTIME (${_gf_runtime}) is not a FreeBSD runtime: a FreeBSD build "
                                "links libc++ 23 built for the target (llvm-23.1.7-freebsd-<processor>)")
        endif()
    else()
        file(GLOB _gf_musl_loader "${CMAKE_SYSROOT}/lib/ld-musl-*.so.1")
    endif()
    if(_gf_musl_loader)
        string(APPEND _gf_link " -rtlib=compiler-rt -unwindlib=none")
    endif()
    set(_gf_runtime_archives
        "\"${_gf_runtime}/lib/libc++.a\" \"${_gf_runtime}/lib/libc++abi.a\" \"${_gf_runtime}/lib/libunwind.a\" -lm")
    set(CMAKE_CXX_FLAGS_INIT "${_gf_cxx}")
    set(CMAKE_EXE_LINKER_FLAGS_INIT "${_gf_link}")
    set(CMAKE_SHARED_LINKER_FLAGS_INIT "${_gf_link}")
    set(CMAKE_MODULE_LINKER_FLAGS_INIT "${_gf_link}")
    set(CMAKE_CXX_STANDARD_LIBRARIES_INIT "${_gf_runtime_archives}")
    set(GUI_FORMS_STATIC_CXX_RUNTIME ON CACHE BOOL "The C++ runtime is linked statically (cmake/llvm.cmake)" FORCE)
    # A -DCMAKE_<...>_FLAGS on the command line replaces the _INIT value
    # (template_harness sanitizer_options passes the sanitizer flags that way
    # on Linux), which would silently select libstdc++ or the distribution's
    # libc++; a tree configured before the harness runtime has the old cached
    # values. Such a value gets the library flags appended once, at the
    # configure that first sees it: compile flags until they name -nostdinc++,
    # link flags until they name -nostdlib++, and the standard libraries
    # until they name libc++abi.a. CMakeLists.txt then refuses any tree whose
    # C++ library is not libc++ 23.
    foreach(_gf_variable CMAKE_CXX_FLAGS CMAKE_EXE_LINKER_FLAGS CMAKE_SHARED_LINKER_FLAGS
            CMAKE_MODULE_LINKER_FLAGS CMAKE_CXX_STANDARD_LIBRARIES)
        if(_gf_variable STREQUAL "CMAKE_CXX_FLAGS")
            set(_gf_added "${_gf_cxx}")
            set(_gf_marker "-nostdinc\\+\\+")
            # A tree configured before compiling stopped naming -stdlib
            # (2026-11-17) caches it; clang reports it unused on every compile.
            if(DEFINED CACHE{CMAKE_CXX_FLAGS} AND "$CACHE{CMAKE_CXX_FLAGS}" MATCHES "-stdlib=libc\\+\\+")
                string(REPLACE "-stdlib=libc++" "" _gf_stripped "$CACHE{CMAKE_CXX_FLAGS}")
                string(STRIP "${_gf_stripped}" _gf_stripped)
                set(CMAKE_CXX_FLAGS "${_gf_stripped}" CACHE STRING
                    "Flags with the Linux C++ library (cmake/llvm.cmake)" FORCE)
            endif()
        elseif(_gf_variable STREQUAL "CMAKE_CXX_STANDARD_LIBRARIES")
            set(_gf_added "${_gf_runtime_archives}")
            set(_gf_marker "libc\\+\\+abi\\.a")
        else()
            set(_gf_added "${_gf_link}")
            set(_gf_marker "-nostdlib\\+\\+")
        endif()
        if(DEFINED CACHE{${_gf_variable}} AND NOT "$CACHE{${_gf_variable}}" MATCHES "${_gf_marker}")
            set(${_gf_variable} "$CACHE{${_gf_variable}} ${_gf_added}" CACHE STRING
                "Flags with the Linux C++ library (cmake/llvm.cmake)" FORCE)
        endif()
    endforeach()
endif()
# LLVM 23's post-register-allocation machine sinking can move a copy into a
# landing pad, over the exception pointer, and the catch then crashes
# (llvm/llvm-project#224802, fixed in LLVM 24 and in our gf2 package). A
# compiler without the fix compiles C++ without that pass; flags given on
# the command line, or cached by an older tree, get the switch once. Windows'
# C++ ABI has no landing pads.
if(NOT _gf_in_try_compile AND NOT CMAKE_SYSTEM_NAME STREQUAL "Windows" AND NOT CMAKE_HOST_WIN32)
    execute_process(COMMAND "${_gf_clangxx}" --version OUTPUT_VARIABLE _gf_clang_version ERROR_QUIET)
    if(_gf_clang_version MATCHES "clang version 23\\." AND NOT _gf_clang_version MATCHES "^gf([2-9]|[1-9][0-9]+) ")
        foreach(_gf_variable IN ITEMS CMAKE_CXX_FLAGS CMAKE_OBJCXX_FLAGS)
            string(APPEND ${_gf_variable}_INIT " -mllvm -disable-postra-machine-sink")
            if(DEFINED CACHE{${_gf_variable}} AND NOT "$CACHE{${_gf_variable}}" MATCHES "-disable-postra-machine-sink")
                set(${_gf_variable} "$CACHE{${_gf_variable}} -mllvm -disable-postra-machine-sink" CACHE STRING
                    "Flags without post-RA machine sinking (llvm.cmake)" FORCE)
            endif()
        endforeach()
    endif()
endif()
# The same for lld: a link variable given on the command line (or cached
# by a tree configured before lld was pinned) gets the lld flags appended
# once, until it names --ld-path. llvm-check-linker.cmake refuses a tree
# whose --ld-path names another program.
#
# A --ld-path naming a program that is not on this machine is another
# machine's path for the pinned linker (settings carried from a CI workspace,
# gui_forms_tests#12: /Users/runner/work/gui_forms/... on gui_forms_tests'
# runner): it is replaced by the linker found here, by identity, above. An
# existing program stays, for llvm-check-linker.cmake to accept (same
# program) or refuse.
foreach(_gf_variable CMAKE_EXE_LINKER_FLAGS CMAKE_SHARED_LINKER_FLAGS CMAKE_MODULE_LINKER_FLAGS)
    if(NOT DEFINED CACHE{${_gf_variable}})
        continue()
    endif()
    set(_gf_lld_flags "$CACHE{${_gf_variable}}")
    if(NOT _gf_lld_flags MATCHES "--ld-path=")
        set(${_gf_variable} "${_gf_lld_flags} ${_gf_use_lld}" CACHE STRING
            "Flags with the pinned lld (cmake/llvm.cmake)" FORCE)
        continue()
    endif()
    string(REGEX MATCHALL "--ld-path=[^\" ]+" _gf_lld_named "${_gf_lld_flags}")
    set(_gf_lld_stale FALSE)
    foreach(_gf_lld_entry IN LISTS _gf_lld_named)
        string(REPLACE "--ld-path=" "" _gf_lld_entry_path "${_gf_lld_entry}")
        if(NOT EXISTS "${_gf_lld_entry_path}")
            set(_gf_lld_stale TRUE)
            string(REPLACE "${_gf_lld_entry}" "--ld-path=${GUI_FORMS_LLD}" _gf_lld_flags "${_gf_lld_flags}")
            if(NOT _gf_in_try_compile)
                message(STATUS "GUI.Forms: ${_gf_variable} named ${_gf_lld_entry_path}, which is not here; "
                               "it now names the pinned linker found here, ${GUI_FORMS_LLD}")
            endif()
        endif()
    endforeach()
    if(_gf_lld_stale)
        set(${_gf_variable} "${_gf_lld_flags}" CACHE STRING "Flags with the pinned lld (cmake/llvm.cmake)" FORCE)
    endif()
endforeach()
