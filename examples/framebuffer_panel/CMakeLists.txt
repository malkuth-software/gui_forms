# The framebuffer panel against an installed GUI.Forms whose Application
# carries the framebuffer host (GUI_FORMS_ENABLE_FRAMEBUFFER_HOST). The
# GUI.Forms tree builds the same program as gui_forms_framebuffer_panel.
cmake_minimum_required(VERSION 3.25)
project(GUIFormsFramebufferPanelExample LANGUAGES CXX)
find_package(GUIForms 1.0 CONFIG REQUIRED COMPONENTS Application)
add_executable(framebuffer_panel main.cpp)
target_compile_features(framebuffer_panel PRIVATE cxx_std_20)
target_link_libraries(framebuffer_panel PRIVATE GUIForms::Application)
# All of the program's allocations on STXlib's allocator.
gui_forms_use_library_allocator(framebuffer_panel)
