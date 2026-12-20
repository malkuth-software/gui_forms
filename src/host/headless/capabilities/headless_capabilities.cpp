#include "headless_capabilities.hpp"

#include <sstream>

namespace gui_forms::host {

HostCapabilities headless_capabilities() {
    HostCapabilities capabilities{HostCapabilities::current_protocol_version,
            "headless-reference",
            HostCapability::lifecycle |
                HostCapability::scale_notifications |
                HostCapability::occlusion |
                HostCapability::scheduled_wake |
                HostCapability::pointer_input |
                HostCapability::keyboard_input |
                HostCapability::text_composition |
                HostCapability::monitor_geometry |
                HostCapability::pointer_capture |
                HostCapability::cursor |
                HostCapability::clipboard |
                HostCapability::clipboard_images |
                HostCapability::typed_drag_destination |
                // The reference host simulates a drag to other programs:
                // tests end it (HeadlessHostServices::finish_drag_source).
                HostCapability::typed_drag_source |
                HostCapability::dialogs |
                HostCapability::sound_cues |
                HostCapability::notification_area |
                HostCapability::notification_area_messages |
                HostCapability::notification_area_menus |
                HostCapability::runtime_windows |
                HostCapability::window_frames |
                HostCapability::screen_pointer |
                HostCapability::window_at_point |
                HostCapability::window_ordering |
                // The reference host simulates the compositor: tests report
                // its state (HostCompositorEvent) and the services record the
                // backdrop applied.
                HostCapability::transparent_windows |
                HostCapability::window_backdrops |
                HostCapability::compositor_notifications |
                HostCapability::presentation_preferences |
                HostCapability::transient_surfaces |
                // The reference host simulates a platform that shapes
                // corners: tests set what it reports
                // (HeadlessHostServices::set_corner_report).
                HostCapability::window_corners |
                // Tests dispatch HostWindowStateEvent themselves.
                HostCapability::window_state_reports |
                // The reference host simulates relative pointer mode:
                // tests dispatch HostRelativeMotionEvent and the services
                // record each request and warp
                // (HeadlessHostServices::relative_pointer_requests).
                HostCapability::relative_pointer |
                HostCapability::raw_pointer_motion |
                HostCapability::pointer_confinement |
                HostCapability::pointer_warp |
                // The reference host records each address it is asked to
                // open (HeadlessHostServices::opened_urls) and opens none.
                HostCapability::open_url |
                // The reference host renders and keeps each print job's
                // sheets (HeadlessHostServices::printed_jobs) and prints
                // none, as a facility with its own dialog would take them.
                HostCapability::printing | HostCapability::print_dialog |
                // The reference host keeps each desktop notification it is
                // asked to show (HeadlessHostServices::desktop_notification)
                // and shows none; tests report what the user did.
                HostCapability::desktop_notifications |
                // Hosted content is real: the platform's process
                // implementation runs under the reference host too.
                HostCapability::hosted_content,
            // The reference host reports the PC convention.
            pc_key_map()};
    // The simulated platform may report either corner shape.
    capabilities.window_corner_shapes = WindowCornerShapes{true, true};
#if defined(GUI_FORMS_HIGH_INTEGRITY)
    // Not compiled in a high-integrity build (cmake/HighIntegrity.cmake).
    capabilities.available = without_capability(capabilities.available,
                                                high_integrity_compiled_out_capabilities);
#endif
    return capabilities;
}
} // namespace gui_forms::host
