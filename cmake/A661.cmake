# gui_forms.a661 (GUIForms::A661): ARINC 661 definition files read into a
# model, translated into GUI.Forms forms, and addressed in process
# (docs/user/a661-definition-files.md). A static library of its own over
# the controls: no control names an ARINC 661 type. Not built in a
# high-integrity build, whose XML readers and writers are fixed-block ones
# without read_xml and write_xml.
include(GNUInstallDirs)
get_filename_component(_gui_a661_root "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
add_library(gui_forms_a661 STATIC
    "${_gui_a661_root}/src/a661/definition/definition.cpp"
    "${_gui_a661_root}/src/a661/display/display.cpp"
    "${_gui_a661_root}/src/a661/display/display_tools.cpp"
    "${_gui_a661_root}/src/a661/translation/translation.cpp"
    "${_gui_a661_root}/src/a661/values/values.cpp"
    "${_gui_a661_root}/src/a661/widget_types/widget_types.cpp")
add_library(GUIForms::A661 ALIAS gui_forms_a661)
set_target_properties(gui_forms_a661 PROPERTIES EXPORT_NAME A661 POSITION_INDEPENDENT_CODE ON)
target_compile_features(gui_forms_a661 PUBLIC cxx_std_20)
target_include_directories(gui_forms_a661 PUBLIC
    $<BUILD_INTERFACE:${_gui_a661_root}/include> $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
# The reader walks the core's located XML document (src/core/xml), which is
# stxlib::xml's, in stxlib::algorithms; the display's model tools read
# their arguments with the core's JSON reader (src/core/json). No public
# a661 header includes either.
target_link_libraries(gui_forms_a661 PUBLIC gui_forms_controls PRIVATE stxlib::algorithms)
install(TARGETS gui_forms_a661 EXPORT GUIFormsA661Targets ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
install(EXPORT GUIFormsA661Targets NAMESPACE GUIForms:: DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/GUIForms)
# The widget map's type and event codes are J661's data.
install(FILES "${_gui_a661_root}/docs/_static/j661-notice.txt"
        DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/GUIForms RENAME j661-NOTICE.txt)
