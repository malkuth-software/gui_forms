# The macOS host's sources (gui_forms_host_macos), relative to the source
# root: one list for the host library (CMakeLists.txt) and for a guest
# module, which compiles them itself with its own Objective-C class prefix
# (cmake/Guest.cmake, gui_forms_guest_module), so that every module's
# classes are its own. Sets GUI_FORMS_MACOS_HOST_SOURCES.

set(GUI_FORMS_MACOS_HOST_SOURCES
    src/surface/macos/application/macos_host.mm
    src/surface/macos/application/macos_application_run.mm
    src/surface/macos/application/macos_host_start.mm
    src/surface/macos/application/macos_identity_icon.mm
    src/surface/macos/application/macos_window_delegates.mm
    src/surface/macos/application/macos_window_requests.mm
    src/surface/macos/application/macos_main_work.mm
    src/surface/macos/application/macos_values.mm
    src/surface/macos/application/macos_bundled_fonts.mm
    src/surface/macos/application/macos_splashscreen.mm
    src/host/macos/application/live_surface_damage.cpp
    src/surface/macos/view/macos_view.mm
    src/surface/macos/view/macos_view_scheduling.mm
    src/surface/macos/view/macos_view_drawing.mm
    src/surface/macos/view/macos_view_input.mm
    src/surface/macos/view/macos_touch_source.mm
    src/host/touch/touch_contact_rules.cpp
    src/host/touch/touch_digitizer.cpp
    src/host/touch/touch_glass_mapping.cpp
    src/host/touch/touch_hid_descriptor.cpp
    src/host/touch/touch_surface_routes.cpp
    src/surface/macos/view/macos_view_accessibility.mm
    src/surface/macos/view/macos_view_diagnostics.mm
    src/surface/macos/accessibility/macos_accessibility_element.mm
    src/surface/macos/accessibility/macos_accessibility_text.mm
    src/surface/macos/application/application_menu.mm
    src/surface/macos/services/appkit_host_services.mm
    src/surface/macos/services/appkit_clipboard_image.mm
    src/surface/macos/services/appkit_printing.mm
    src/surface/macos/services/appkit_status_items.mm
    src/surface/macos/compositor/macos_compositor.mm
    src/host/macos/locale/icu_date_pattern.cpp)
# The user's locale (CoreFoundation) and desktop notifications, which a
# high-integrity build does not compile (cmake/HighIntegrity.cmake).
if(NOT GUI_FORMS_HIGH_INTEGRITY)
    list(APPEND GUI_FORMS_MACOS_HOST_SOURCES
        src/surface/macos/locale/macos_locale.cpp
        src/surface/macos/services/appkit_desktop_notifications.mm)
endif()
# The guest's macOS host (cmake/Guest.cmake).
if(GUI_FORMS_GUEST)
    list(APPEND GUI_FORMS_MACOS_HOST_SOURCES src/surface/macos/application/macos_guest.mm)
endif()
