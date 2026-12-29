# GUI.Forms' gate tier: class tests that gate a GUI.Forms commit before
# anything pins it (owner, 2026-12-28: "everything pinnable dictates a
# cascade- if it pins, then anything upstream of it needs its own tests").
#
# Built like examples/reference, against the installed SDK and its public
# headers only; tools/ci_build.py builds it and runs its ctest after the
# examples', on every leg (a macOS cross leg's Mac runs it from the job).
# Each program tests a class of fault, with a negative control that shows
# the check still sees the fault. Regression and behaviour suites stay in
# gui_forms_tests.
#
# Budget: at most four programs, under 30 s of compile per leg, no goldens
# or fixtures (each test computes what it expects), each run under 5 s.
cmake_minimum_required(VERSION 3.25)
project(GUIFormsGate LANGUAGES CXX)

find_package(GUIForms 1.0 CONFIG REQUIRED COMPONENTS Controls Application)

enable_testing()
foreach(gate_name IN ITEMS thin_marks_gate collection_state_gate layout_events_gate launch_arguments_gate)
    add_executable(${gate_name} ${gate_name}.cpp)
    target_compile_features(${gate_name} PRIVATE cxx_std_20)
    target_link_libraries(${gate_name} PRIVATE GUIForms::Controls)
    # The kept text class captures through the offscreen raster, which is
    # the Application library's.
    if(gate_name STREQUAL "layout_events_gate")
        target_link_libraries(${gate_name} PRIVATE GUIForms::Application)
    endif()
    # Keep the selected SDK ahead of an older GUI.Forms installation in the
    # compiler's normal include search path.
    set_target_properties(${gate_name} PROPERTIES NO_SYSTEM_FROM_IMPORTED TRUE)
    add_test(NAME ${gate_name} COMMAND ${gate_name})
    set_tests_properties(${gate_name} PROPERTIES TIMEOUT 15)
endforeach()
