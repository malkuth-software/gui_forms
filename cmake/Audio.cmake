include(GNUInstallDirs)
find_package(Threads REQUIRED)
get_filename_component(_gui_audio_root "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
# GUIForms::Audio is the membrane over STXlib's stxlib::audio (device
# streams on every host, the resampler) with stx_vorbis for Ogg; both come
# from the stx package (cmake/Stx.cmake). No third-party audio code is
# fetched or built, and no host backend is chosen here: stxlib::audio builds
# each host's own (WASAPI, CoreAudio, Pulse and ALSA, OSS, Web Audio) and the
# null backend everywhere, Emscripten included.
if(NOT TARGET stxlib::audio)
    message(FATAL_ERROR "the stx package has no stxlib::audio (stx.lock names an stx before its export)")
endif()
if(NOT TARGET stx_vorbis::stx_vorbis_stb)
    message(FATAL_ERROR "the stx package has no stx_vorbis (GUI_FORMS_BUILD_AUDIO configures it into the package)")
endif()
add_library(gui_forms_audio STATIC
    "${_gui_audio_root}/src/audio/clip.cpp"
    "${_gui_audio_root}/src/audio/device.cpp"
    "${_gui_audio_root}/src/audio/mixer.cpp")
option(GUI_FORMS_BUILD_AUDIO_LOOP_TRANSPORT "Build the development audio loop transport" OFF)
if(GUI_FORMS_BUILD_AUDIO_LOOP_TRANSPORT)
    target_sources(gui_forms_audio PRIVATE
        "${_gui_audio_root}/src/audio/loop_transport/loop_transport.cpp"
        "${_gui_audio_root}/src/audio/loop_transport/scheduler.cpp")
    # audio.hpp declares the loop transport only under this definition, and the
    # installed library holds it, so installed consumers must see it too.
    target_compile_definitions(gui_forms_audio PUBLIC GUI_FORMS_AUDIO_LOOP_TRANSPORT)
endif()
add_library(GUIForms::Audio ALIAS gui_forms_audio)
set_target_properties(gui_forms_audio PROPERTIES EXPORT_NAME Audio)
target_compile_features(gui_forms_audio PUBLIC cxx_std_20)
target_include_directories(gui_forms_audio PUBLIC
    $<BUILD_INTERFACE:${_gui_audio_root}/include> $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
# The public header is std only (the membrane): STXlib, stxlib::audio and the
# decoder are private. Its buffers come from GUI.Forms' library seam
# (GUIForms::Memory), not the engine's Core.
target_link_libraries(gui_forms_audio PUBLIC GUIForms::Threading GUIForms::Memory
    PRIVATE stxlib::boundary stxlib::state stxlib::audio stx_vorbis::stx_vorbis_stb Threads::Threads)
# The audio tests (gui_forms_tests) drive the service through its testing
# hooks, compiled into the library of the tree the test cache is packed from,
# as the tree with the tests compiled it before they moved.
if(GUI_FORMS_TEST_CACHE)
    target_compile_definitions(gui_forms_audio PRIVATE GUI_FORMS_AUDIO_TESTING)
endif()
install(TARGETS gui_forms_audio EXPORT GUIFormsAudioTargets ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
if(GUI_FORMS_BUILD_AUDIO_LOOP_TRANSPORT)
    # The component a consumer names to require the loop transport: Audio built
    # with it. It adds nothing to Audio's own usage requirements.
    add_library(gui_forms_audio_loop_transport INTERFACE)
    target_link_libraries(gui_forms_audio_loop_transport INTERFACE gui_forms_audio)
    set_target_properties(gui_forms_audio_loop_transport PROPERTIES EXPORT_NAME AudioLoopTransport)
    add_library(GUIForms::AudioLoopTransport ALIAS gui_forms_audio_loop_transport)
    install(TARGETS gui_forms_audio_loop_transport EXPORT GUIFormsAudioTargets)
    install(DIRECTORY "${_gui_audio_root}/include/gui_forms/audio/loop_transport"
            DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/gui_forms/audio)
endif()
install(EXPORT GUIFormsAudioTargets NAMESPACE GUIForms:: DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/GUIForms)
install(FILES "${_gui_audio_root}/include/gui_forms/audio/audio.hpp" DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/gui_forms/audio)
install(FILES "${GUI_FORMS_STX_PREFIX_DIR}/share/licenses/stx_vorbis/LICENSE"
    DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/GUIForms RENAME stx_vorbis-LICENSE.txt)
