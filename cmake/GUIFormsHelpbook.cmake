# The help pass at build time (help plan stage 4): compiles a program's
# helpbook section from its built-in language file, and from each shipped
# translation, with gui_forms_helpbook_compiler, and embeds the bytes in
# the target. A broken link, or a Show me link to a control the structure
# files do not name, fails the build.
#
#   gui_forms_embed_helpbook(<target>
#       FUNCTION <name> [NAMESPACE <name>]
#       BUILT_IN <locale file>
#       [TRANSLATIONS <locale file>...]
#       [STRUCTURE <structure file>...])
#
# Defines `std::span<const std::byte> <namespace>::<function>() noexcept`
# over the built-in section, and for each translation
# `<function>_<tag>()`, <tag> the file name's C identifier
# (locales-fr-fr.xml gives <function>_locales_fr_fr). Pass the bytes to
# read_helpbook_section.
function(gui_forms_embed_helpbook target)
    cmake_parse_arguments(PARSE_ARGV 1 HELPBOOK "" "FUNCTION;NAMESPACE;BUILT_IN" "TRANSLATIONS;STRUCTURE")
    if(HELPBOOK_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "gui_forms_embed_helpbook: unknown arguments ${HELPBOOK_UNPARSED_ARGUMENTS}")
    endif()
    if(NOT HELPBOOK_FUNCTION MATCHES "^[A-Za-z_][A-Za-z0-9_]*$")
        message(FATAL_ERROR "gui_forms_embed_helpbook: FUNCTION must be one C++ identifier")
    endif()
    if(NOT HELPBOOK_BUILT_IN)
        message(FATAL_ERROR "gui_forms_embed_helpbook: BUILT_IN names the built-in language file")
    endif()
    set(compiler GUIForms::helpbook_compiler)
    if(COMMAND gui_forms_host_tool_for)
        gui_forms_host_tool_for(compiler GUIForms::helpbook_compiler)
    endif()
    if(NOT TARGET ${compiler})
        message(FATAL_ERROR "gui_forms_embed_helpbook: GUIForms::helpbook_compiler is not available "
                            "(build or install GUI.Forms with GUI_FORMS_BUILD_FORM_COMPILER)")
    endif()
    get_filename_component(built_in "${HELPBOOK_BUILT_IN}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
    set(structure_arguments "")
    set(structure_files "")
    foreach(structure IN LISTS HELPBOOK_STRUCTURE)
        get_filename_component(file "${structure}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
        list(APPEND structure_arguments --structure "${file}")
        list(APPEND structure_files "${file}")
    endforeach()
    set(namespace_arguments "")
    if(HELPBOOK_NAMESPACE)
        list(APPEND namespace_arguments --namespace "${HELPBOOK_NAMESPACE}")
    endif()
    set(directory "${CMAKE_CURRENT_BINARY_DIR}/gui_forms_helpbook")
    set(sources "")
    # The built-in section first, then one per translation.
    set(languages "")
    list(APPEND languages "")
    foreach(translation IN LISTS HELPBOOK_TRANSLATIONS)
        list(APPEND languages "${translation}")
    endforeach()
    foreach(translation IN LISTS languages)
        set(function "${HELPBOOK_FUNCTION}")
        set(translation_arguments "")
        set(translation_files "")
        if(translation)
            get_filename_component(file "${translation}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
            get_filename_component(leaf "${file}" NAME_WE)
            string(MAKE_C_IDENTIFIER "${leaf}" leaf)
            set(function "${HELPBOOK_FUNCTION}_${leaf}")
            list(APPEND translation_arguments --translation "${file}")
            list(APPEND translation_files "${file}")
        endif()
        string(MAKE_C_IDENTIFIER "${target}_${function}" name)
        set(source "${directory}/${name}.cpp")
        add_custom_command(
            OUTPUT "${source}"
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${directory}"
            COMMAND ${compiler} --built-in "${built_in}" ${translation_arguments} ${structure_arguments}
                    --embed "${source}" --function "${function}" ${namespace_arguments}
            DEPENDS "${built_in}" ${translation_files} ${structure_files} "$<TARGET_FILE:${compiler}>"
            COMMENT "Compiling the help of ${HELPBOOK_BUILT_IN} ${translation}"
            VERBATIM)
        list(APPEND sources "${source}")
    endforeach()
    target_sources(${target} PRIVATE ${sources})
endfunction()
