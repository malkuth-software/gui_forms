# GUI.Forms application identity: one declaration of a program's icon,
# name, version, vendor and application identifier, carried in its
# executable and package the way each OS expects them:
#
#   gui_forms_application_identity(<target>
#       NAME "<display name>" ID <reverse-DNS identifier>
#       VERSION <major[.minor[.patch[.build]]]>[-suffix] VENDOR "<vendor>"
#       ICON <one source image: an .svg file, or a .png of 256 to 4096 pixels>
#       [ICNS <an .icns made with Apple's iconutil, committed>]
#       [DESCRIPTION "<one line>"] [COPYRIGHT "<text>"] [WEBSITE https://...]
#       [CATEGORIES "Graphics;2DGraphics;"] [LINUX_EXEC <command>] [NO_TEST])
#
# From the one image the build's own tool (gui_forms_icon_tool,
# tools/icon_tool/; GUI.Forms' vector drawing and PNG code, no ImageMagick
# or iconutil, so a cross build on any host makes the same files) makes:
# - Windows: <target>.ico (16 to 256 pixels) and a resource script with
#   ICON 1 over it, VERSIONINFO 1 and the application manifest as
#   RT_MANIFEST 1 (per-monitor-v2 DPI awareness, long paths, the UTF-8
#   code page, Windows 10 and 11, Common Controls 6, asInvoker). The
#   toolchain's resource compiler (llvm-rc in GUI.Forms' Windows
#   toolchains) compiles it and the linker writes it as the image's .rsrc,
#   so Explorer, the taskbar and resource editors see and can edit them.
#   Icons, version information and the manifest are the image's editable
#   resources; nothing else moves out of the binary.
# - macOS: <target>.icns (16 to 1024 pixels), or the ICNS file as it is
#   when one is given, in the bundle's Resources and
#   the Info.plist keys (CFBundleIconFile, CFBundleIdentifier,
#   CFBundleName, the two versions, the copyright), through the target's
#   MACOSX_BUNDLE_* properties and, unless the target names its own
#   MACOSX_BUNDLE_INFO_PLIST, GUI.Forms' template
#   (GUIFormsApplicationInfo.plist.in). A target with its own template
#   keeps it; the template must read the MACOSX_BUNDLE_* values.
# - Linux and the other X11 systems: share/applications/<ID>.desktop and
#   share/icons/hicolor/<n>x<n>/apps/<ID>.png (16 to 512; scalable/ for an
#   SVG source), staged in the build tree and installed under
#   CMAKE_INSTALL_DATADIR ("share").
# - everywhere: the identity compiled into the program
#   (gui_forms/application/application_identity), so the hosts show the
#   icon on a window that sets none (the Windows window class and WM_SETICON
#   from ICON 1, _NET_WM_ICON and WM_CLASS on X11, the AppKit dock for an
#   unbundled program) and the business card names the program before any
#   set_program_identity.
#
# Each target declares once. Unless NO_TEST, a test
# <target>_application_identity checks the result where it is made
# (tools/check_application_identity.py): the Windows image's ICON group,
# VERSIONINFO and manifest (llvm-readobj --coff-resources), the macOS
# bundle's Info.plist naming an .icns its Resources hold, and the Linux
# staged tree's .desktop file and icon sizes.
#
# Resource scripts on Windows: CMake's Windows platform modules enable RC
# with C or C++ (Platform/Windows-MSVC, Windows-GNU and Windows-Clang), so a
# project naming only CXX has it already; this file enables it at file
# scope otherwise, where enable_language may be called.
include_guard(GLOBAL)

if(WIN32)
    get_property(_gf_identity_languages GLOBAL PROPERTY ENABLED_LANGUAGES)
    if(NOT "RC" IN_LIST _gf_identity_languages)
        enable_language(RC)
    endif()
    unset(_gf_identity_languages)
endif()

# `text` with XML's five specials escaped, into `variable`.
function(_gui_forms_identity_xml variable text)
    string(REPLACE "&" "&amp;" text "${text}")
    string(REPLACE "<" "&lt;" text "${text}")
    string(REPLACE ">" "&gt;" text "${text}")
    string(REPLACE "\"" "&quot;" text "${text}")
    string(REPLACE "'" "&apos;" text "${text}")
    set(${variable} "${text}" PARENT_SCOPE)
endfunction()

# `text` as a resource script string's contents ('"' doubled, '\' doubled).
function(_gui_forms_identity_rc variable text)
    string(REPLACE "\\" "\\\\" text "${text}")
    string(REPLACE "\"" "\"\"" text "${text}")
    set(${variable} "${text}" PARENT_SCOPE)
endfunction()

# The checker, beside this file in an SDK and in tools/ in the source tree.
function(_gui_forms_identity_checker variable)
    set(found "")
    foreach(candidate IN ITEMS "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/check_application_identity.py"
                               "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../tools/check_application_identity.py")
        if(EXISTS "${candidate}")
            get_filename_component(found "${candidate}" ABSOLUTE)
            break()
        endif()
    endforeach()
    set(${variable} "${found}" PARENT_SCOPE)
endfunction()

function(gui_forms_application_identity target)
    cmake_parse_arguments(PARSE_ARGV 1 _gf "NO_TEST"
                          "NAME;ID;VERSION;VENDOR;ICON;ICNS;DESCRIPTION;COPYRIGHT;WEBSITE;CATEGORIES;LINUX_EXEC" "")
    set(_gf_where "gui_forms_application_identity(${target})")
    if(_gf_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "${_gf_where}: unknown arguments: ${_gf_UNPARSED_ARGUMENTS}")
    endif()
    if(NOT TARGET ${target})
        message(FATAL_ERROR "${_gf_where}: no target ${target}")
    endif()
    get_target_property(_gf_type ${target} TYPE)
    if(NOT _gf_type STREQUAL "EXECUTABLE")
        message(FATAL_ERROR "${_gf_where}: an identity belongs to an executable, and ${target} is a ${_gf_type}")
    endif()
    get_target_property(_gf_declared ${target} GUI_FORMS_APPLICATION_ID)
    if(_gf_declared)
        message(FATAL_ERROR "${_gf_where}: ${target} declared its identity already (${_gf_declared})")
    endif()
    foreach(_gf_required IN ITEMS NAME ID VERSION VENDOR ICON)
        if("${_gf_${_gf_required}}" STREQUAL "")
            message(FATAL_ERROR "${_gf_where}: ${_gf_required} is required")
        endif()
    endforeach()
    foreach(_gf_field IN ITEMS NAME VENDOR DESCRIPTION COPYRIGHT WEBSITE CATEGORIES LINUX_EXEC)
        if("${_gf_${_gf_field}}" MATCHES "[\n\r]")
            message(FATAL_ERROR "${_gf_where}: ${_gf_field} is one line")
        endif()
    endforeach()
    if(NOT _gf_ID MATCHES "^[A-Za-z][A-Za-z0-9_-]*(\\.[A-Za-z0-9_][A-Za-z0-9_-]*)+$")
        message(FATAL_ERROR "${_gf_where}: ID is a reverse-DNS identifier (com.example.ledger), not ${_gf_ID}")
    endif()
    if(NOT _gf_VERSION MATCHES "^([0-9]+)(\\.([0-9]+))?(\\.([0-9]+))?(\\.([0-9]+))?([-+][0-9A-Za-z.+-]*)?$")
        message(FATAL_ERROR "${_gf_where}: VERSION is major[.minor[.patch[.build]]] with an optional -suffix, "
                            "not ${_gf_VERSION}")
    endif()
    set(_gf_v1 "${CMAKE_MATCH_1}")
    set(_gf_v2 "${CMAKE_MATCH_3}")
    set(_gf_v3 "${CMAKE_MATCH_5}")
    set(_gf_v4 "${CMAKE_MATCH_7}")
    foreach(_gf_part IN ITEMS _gf_v2 _gf_v3 _gf_v4)
        if("${${_gf_part}}" STREQUAL "")
            set(${_gf_part} 0)
        endif()
    endforeach()
    foreach(_gf_part IN ITEMS _gf_v1 _gf_v2 _gf_v3 _gf_v4)
        if(${${_gf_part}} GREATER 65535)
            message(FATAL_ERROR "${_gf_where}: each VERSION number is at most 65535 (VERSIONINFO)")
        endif()
    endforeach()
    set(_gf_numeric "${_gf_v1}.${_gf_v2}.${_gf_v3}")
    if(_gf_WEBSITE AND NOT _gf_WEBSITE MATCHES "^https://")
        message(FATAL_ERROR "${_gf_where}: WEBSITE is an https:// address")
    endif()
    get_filename_component(_gf_icon "${_gf_ICON}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
    if(NOT EXISTS "${_gf_icon}")
        message(FATAL_ERROR "${_gf_where}: ICON ${_gf_icon} does not exist")
    endif()
    get_filename_component(_gf_icon_extension "${_gf_icon}" LAST_EXT)
    string(TOLOWER "${_gf_icon_extension}" _gf_icon_extension)
    if(NOT _gf_icon_extension STREQUAL ".svg" AND NOT _gf_icon_extension STREQUAL ".png")
        message(FATAL_ERROR "${_gf_where}: ICON is one .svg file or one .png file of 256 pixels or more")
    endif()
    set(_gf_given_icns "")
    if(NOT "${_gf_ICNS}" STREQUAL "")
        get_filename_component(_gf_given_icns "${_gf_ICNS}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
        if(NOT EXISTS "${_gf_given_icns}" OR NOT _gf_given_icns MATCHES "\\.icns$")
            message(FATAL_ERROR "${_gf_where}: ICNS is an .icns file that exists, not ${_gf_given_icns}")
        endif()
    endif()

    # The tool: the build's own, the SDK's, or a cross build's host one. The
    # host-tools state is read from its global property: an app that adds
    # GUI.Forms with add_subdirectory() calls this from its own directory,
    # where HostTools.cmake's variable is not set.
    get_property(_gf_use_host_tools GLOBAL PROPERTY GUI_FORMS_USE_HOST_TOOLS)
    if(TARGET GUIForms::icon_tool)
        set(_gf_tool GUIForms::icon_tool)
    elseif(TARGET gui_forms_icon_tool)
        set(_gf_tool gui_forms_icon_tool)
    elseif(_gf_use_host_tools)
        # A cross build runs the host's (cmake/HostTools.cmake).
        set(_gf_tool GUIForms::icon_tool)
    else()
        message(FATAL_ERROR "${_gf_where}: no gui_forms_icon_tool (GUI.Forms builds it with the form compiler, "
                            "GUI_FORMS_BUILD_FORM_COMPILER)")
    endif()
    if(COMMAND gui_forms_host_tool_for)
        gui_forms_host_tool_for(_gf_tool ${_gf_tool})
    endif()

    set(_gf_dir "${CMAKE_CURRENT_BINARY_DIR}/gui_forms_identity/${target}")
    set(_gf_runtime "${_gf_dir}/application_identity.cpp")
    set(_gf_outputs "${_gf_runtime}")
    set(_gf_tool_arguments --source "${_gf_icon}" --name "${_gf_NAME}" --identifier "${_gf_ID}"
                           --version "${_gf_VERSION}" --vendor "${_gf_VENDOR}" --runtime "${_gf_runtime}")
    foreach(_gf_optional IN ITEMS DESCRIPTION COPYRIGHT WEBSITE)
        if(NOT "${_gf_${_gf_optional}}" STREQUAL "")
            string(TOLOWER "${_gf_optional}" _gf_flag)
            list(APPEND _gf_tool_arguments "--${_gf_flag}" "${_gf_${_gf_optional}}")
        endif()
    endforeach()
    set(_gf_platform_sources "")

    if(WIN32)
        # The ICON resource carries the pixels; nothing is compiled in twice.
        set(_gf_ico "${_gf_dir}/${target}.ico")
        list(APPEND _gf_outputs "${_gf_ico}")
        list(APPEND _gf_tool_arguments --ico "${_gf_ico}")
        _gui_forms_identity_xml(_gf_xml_id "${_gf_ID}")
        _gui_forms_identity_xml(_gf_xml_name "${_gf_NAME}")
        set(_gf_manifest "${_gf_dir}/${target}.manifest")
        file(CONFIGURE OUTPUT "${_gf_manifest}" @ONLY CONTENT [=[
<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<!-- GUI.Forms application identity (gui_forms_application_identity): the application manifest. -->
<assembly xmlns="urn:schemas-microsoft-com:asm.v1" manifestVersion="1.0">
  <assemblyIdentity type="win32" name="@_gf_xml_id@" version="@_gf_v1@.@_gf_v2@.@_gf_v3@.@_gf_v4@"/>
  <description>@_gf_xml_name@</description>
  <dependency>
    <dependentAssembly>
      <assemblyIdentity type="win32" name="Microsoft.Windows.Common-Controls" version="6.0.0.0"
                        processorArchitecture="*" publicKeyToken="6595b64144ccf1df" language="*"/>
    </dependentAssembly>
  </dependency>
  <compatibility xmlns="urn:schemas-microsoft-com:compatibility.v1">
    <application>
      <!-- Windows 10 and Windows 11 -->
      <supportedOS Id="{8e0f7a12-bfb3-4fe8-b9a5-48fd50a15a9a}"/>
    </application>
  </compatibility>
  <application xmlns="urn:schemas-microsoft-com:asm.v3">
    <windowsSettings>
      <dpiAware xmlns="http://schemas.microsoft.com/SMI/2005/WindowsSettings">true/pm</dpiAware>
      <dpiAwareness xmlns="http://schemas.microsoft.com/SMI/2016/WindowsSettings">PerMonitorV2</dpiAwareness>
      <longPathAware xmlns="http://schemas.microsoft.com/SMI/2016/WindowsSettings">true</longPathAware>
      <activeCodePage xmlns="http://schemas.microsoft.com/SMI/2019/WindowsSettings">UTF-8</activeCodePage>
    </windowsSettings>
  </application>
  <trustInfo xmlns="urn:schemas-microsoft-com:asm.v3">
    <security>
      <requestedPrivileges>
        <requestedExecutionLevel level="asInvoker" uiAccess="false"/>
      </requestedPrivileges>
    </security>
  </trustInfo>
</assembly>
]=])
        foreach(_gf_field IN ITEMS NAME VENDOR DESCRIPTION COPYRIGHT VERSION)
            _gui_forms_identity_rc(_gf_rc_${_gf_field} "${_gf_${_gf_field}}")
        endforeach()
        if(_gf_rc_DESCRIPTION STREQUAL "")
            set(_gf_rc_DESCRIPTION "${_gf_rc_NAME}")
        endif()
        set(_gf_rc_ID "${_gf_ID}")
        set(_gf_rc_ico "${_gf_ico}")
        set(_gf_rc_manifest "${_gf_manifest}")
        # OriginalFilename follows the target's file name, a generator
        # expression: configured as a token here, then finished by
        # file(GENERATE) below.
        set(_gf_rc_original "GUI_FORMS_IDENTITY_ORIGINAL_FILENAME")
        # The fixed-info values are numbers: no Windows header is included,
        # so the script compiles with any toolchain's resource headers or
        # none (VS_FFI_FILEFLAGSMASK 0x3F, VOS_NT_WINDOWS32 0x40004,
        # VFT_APP 1, VFT2_UNKNOWN 0; RT_MANIFEST 24).
        set(_gf_rc "${_gf_dir}/${target}_identity.rc")
        file(CONFIGURE OUTPUT "${_gf_rc}" @ONLY CONTENT [=[
// GUI.Forms application identity (gui_forms_application_identity); generated, do not edit.
#pragma code_page(65001)

1 ICON "@_gf_rc_ico@"
1 24 "@_gf_rc_manifest@"

1 VERSIONINFO
FILEVERSION @_gf_v1@,@_gf_v2@,@_gf_v3@,@_gf_v4@
PRODUCTVERSION @_gf_v1@,@_gf_v2@,@_gf_v3@,@_gf_v4@
FILEFLAGSMASK 0x3F
FILEFLAGS 0x0
FILEOS 0x40004
FILETYPE 0x1
FILESUBTYPE 0x0
BEGIN
  BLOCK "StringFileInfo"
  BEGIN
    BLOCK "040904B0"
    BEGIN
      VALUE "CompanyName", "@_gf_rc_VENDOR@"
      VALUE "FileDescription", "@_gf_rc_DESCRIPTION@"
      VALUE "FileVersion", "@_gf_rc_VERSION@"
      VALUE "InternalName", "@_gf_rc_ID@"
      VALUE "LegalCopyright", "@_gf_rc_COPYRIGHT@"
      VALUE "OriginalFilename", "@_gf_rc_original@"
      VALUE "ProductName", "@_gf_rc_NAME@"
      VALUE "ProductVersion", "@_gf_rc_VERSION@"
    END
  END
  BLOCK "VarFileInfo"
  BEGIN
    VALUE "Translation", 0x0409, 1200
  END
END
]=])
        file(READ "${_gf_rc}" _gf_rc_text)
        string(REPLACE "GUI_FORMS_IDENTITY_ORIGINAL_FILENAME" "$<TARGET_FILE_NAME:${target}>" _gf_rc_text "${_gf_rc_text}")
        set(_gf_rc_final "${_gf_dir}/${target}.rc")
        file(GENERATE OUTPUT "${_gf_rc_final}" CONTENT "${_gf_rc_text}")
        set_source_files_properties("${_gf_rc_final}" PROPERTIES GENERATED TRUE
                                    OBJECT_DEPENDS "${_gf_ico};${_gf_manifest}")
        list(APPEND _gf_platform_sources "${_gf_rc_final}" "${_gf_ico}")
        # The manifest has one source on every Windows target: the .rc's
        # RT_MANIFEST 1 above. A linker that would embed its own (link.exe,
        # and lld-link under CMake's MSVC rules) is told not to, or the two
        # collide. With clang's GNU-style driver this works because
        # cmake/llvm-windows-msvc-rules.cmake puts CMake's /MANIFEST:EMBED in
        # front of the target's link options.
        if(MSVC OR CMAKE_CXX_SIMULATE_ID STREQUAL "MSVC" OR CMAKE_C_SIMULATE_ID STREQUAL "MSVC")
            target_link_options(${target} PRIVATE "LINKER:/MANIFEST:NO")
        endif()
    elseif(APPLE)
        # An unbundled run shows the compiled-in icon in the dock.
        list(APPEND _gf_tool_arguments --runtime-icon)
        if(_gf_given_icns)
            set(_gf_icns "${_gf_given_icns}")
            set_source_files_properties("${_gf_icns}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
        else()
            set(_gf_icns "${_gf_dir}/${target}.icns")
            list(APPEND _gf_outputs "${_gf_icns}")
            list(APPEND _gf_tool_arguments --icns "${_gf_icns}")
            set_source_files_properties("${_gf_icns}" PROPERTIES GENERATED TRUE MACOSX_PACKAGE_LOCATION Resources)
        endif()
        get_filename_component(_gf_icns_name "${_gf_icns}" NAME)
        list(APPEND _gf_platform_sources "${_gf_icns}")
        foreach(_gf_field IN ITEMS NAME VENDOR COPYRIGHT ID VERSION)
            _gui_forms_identity_xml(_gf_plist_${_gf_field} "${_gf_${_gf_field}}")
        endforeach()
        set_target_properties(${target} PROPERTIES
            MACOSX_BUNDLE_BUNDLE_NAME "${_gf_plist_NAME}"
            MACOSX_BUNDLE_GUI_IDENTIFIER "${_gf_plist_ID}"
            MACOSX_BUNDLE_ICON_FILE "${_gf_icns_name}"
            MACOSX_BUNDLE_SHORT_VERSION_STRING "${_gf_numeric}"
            MACOSX_BUNDLE_BUNDLE_VERSION "${_gf_numeric}"
            MACOSX_BUNDLE_LONG_VERSION_STRING "${_gf_plist_VERSION}"
            MACOSX_BUNDLE_INFO_STRING "${_gf_plist_NAME} ${_gf_plist_VERSION}, ${_gf_plist_VENDOR}"
            MACOSX_BUNDLE_COPYRIGHT "${_gf_plist_COPYRIGHT}")
        get_target_property(_gf_plist ${target} MACOSX_BUNDLE_INFO_PLIST)
        if(NOT _gf_plist)
            set_target_properties(${target} PROPERTIES
                MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/GUIFormsApplicationInfo.plist.in")
        endif()
    elseif(NOT EMSCRIPTEN)
        set(_gf_share "${_gf_dir}/share")
        set(_gf_hicolor "${_gf_share}/icons/hicolor")
        set(_gf_hicolor_stamp "${_gf_hicolor}/48x48/apps/${_gf_ID}.png")
        list(APPEND _gf_outputs "${_gf_hicolor_stamp}")
        list(APPEND _gf_tool_arguments --hicolor "${_gf_hicolor}" --runtime-icon)
        if(_gf_icon_extension STREQUAL ".svg")
            configure_file("${_gf_icon}" "${_gf_hicolor}/scalable/apps/${_gf_ID}.svg" COPYONLY)
        endif()
        if("${_gf_CATEGORIES}" STREQUAL "")
            set(_gf_CATEGORIES "Utility;")
        endif()
        set(_gf_exec "${_gf_LINUX_EXEC}")
        if(_gf_exec STREQUAL "")
            set(_gf_exec "$<TARGET_FILE_NAME:${target}>")
        endif()
        set(_gf_comment "")
        if(NOT "${_gf_DESCRIPTION}" STREQUAL "")
            string(REPLACE "\\" "\\\\" _gf_comment_text "${_gf_DESCRIPTION}")
            set(_gf_comment "Comment=${_gf_comment_text}\n")
        endif()
        string(REPLACE "\\" "\\\\" _gf_desktop_name "${_gf_NAME}")
        file(GENERATE OUTPUT "${_gf_share}/applications/${_gf_ID}.desktop" CONTENT
"[Desktop Entry]
Type=Application
Version=1.5
Name=${_gf_desktop_name}
${_gf_comment}Exec=${_gf_exec}
Icon=${_gf_ID}
Terminal=false
Categories=${_gf_CATEGORIES}
StartupWMClass=${_gf_ID}
")
        if(DEFINED CMAKE_INSTALL_DATADIR)
            set(_gf_datadir "${CMAKE_INSTALL_DATADIR}")
        else()
            set(_gf_datadir share)
        endif()
        install(DIRECTORY "${_gf_share}/" DESTINATION "${_gf_datadir}")
    endif()

    add_custom_command(
        OUTPUT ${_gf_outputs}
        COMMAND ${_gf_tool} ${_gf_tool_arguments}
        DEPENDS "${_gf_icon}" ${_gf_tool}
        COMMENT "GUI.Forms application identity of ${target}: ${_gf_ID} ${_gf_VERSION}"
        VERBATIM)
    target_sources(${target} PRIVATE "${_gf_runtime}" ${_gf_platform_sources})
    set_target_properties(${target} PROPERTIES
        GUI_FORMS_APPLICATION_ID "${_gf_ID}"
        GUI_FORMS_APPLICATION_NAME "${_gf_NAME}"
        GUI_FORMS_APPLICATION_VERSION "${_gf_VERSION}"
        GUI_FORMS_APPLICATION_VENDOR "${_gf_VENDOR}")

    if(_gf_NO_TEST)
        return()
    endif()
    _gui_forms_identity_checker(_gf_checker)
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(NOT _gf_checker OR NOT Python3_Interpreter_FOUND)
        message(STATUS "${_gf_where}: no Python 3 or no checker; the identity test is not registered")
        return()
    endif()
    if(WIN32)
        set(_gf_readobj_hints "")
        foreach(_gf_tool_path IN ITEMS "${CMAKE_RC_COMPILER}" "${CMAKE_CXX_COMPILER}" "${CMAKE_LINKER}")
            if(_gf_tool_path)
                get_filename_component(_gf_tool_dir "${_gf_tool_path}" DIRECTORY)
                list(APPEND _gf_readobj_hints "${_gf_tool_dir}")
            endif()
        endforeach()
        find_program(GUI_FORMS_LLVM_READOBJ NAMES llvm-readobj HINTS ${_gf_readobj_hints})
        if(NOT GUI_FORMS_LLVM_READOBJ)
            message(STATUS "${_gf_where}: no llvm-readobj; the identity test is not registered")
            return()
        endif()
        add_test(NAME ${target}_application_identity
                 COMMAND "${Python3_EXECUTABLE}" -B "${_gf_checker}" windows "$<TARGET_FILE:${target}>"
                         --readobj "${GUI_FORMS_LLVM_READOBJ}")
    elseif(APPLE)
        get_target_property(_gf_bundle ${target} MACOSX_BUNDLE)
        if(NOT _gf_bundle)
            return()
        endif()
        add_test(NAME ${target}_application_identity
                 COMMAND "${Python3_EXECUTABLE}" -B "${_gf_checker}" macos "$<TARGET_BUNDLE_DIR:${target}>"
                         --id "${_gf_ID}")
    elseif(NOT EMSCRIPTEN)
        add_test(NAME ${target}_application_identity
                 COMMAND "${Python3_EXECUTABLE}" -B "${_gf_checker}" linux "${_gf_dir}" --id "${_gf_ID}")
    endif()
endfunction()
