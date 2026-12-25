#pragma once

#include "gui_forms/types/runtime_id/runtime_id.hpp"
#include "gui_forms/export/application_export.hpp"
#include "gui_forms/types.hpp"
#include "gui_forms/presentation/colour_scheme.hpp"
#include "gui_forms/presentation/input_settings.hpp"

#include <chrono>
#include <compare>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

#include <stxlib/optional.hpp>

namespace gui_forms {

class LiveSurface;

// Presentation preferences are logical UI policy and remain independent from
// the native/device pixel scale.
// A window showing GUI.Forms' own theme because its theme has no variant
// for the window's color scheme (Window::theme_fallback, T4 theme
// variants): the application's theme, the scheme it lacks, and the theme
// shown instead (`gui-theme` in that scheme). Colors the application set
// on its controls are suspended while it holds (Control::
// application_colours_suspended).
struct GUI_FORMS_API ThemeFallback final {
    std::string theme_id{};
    ColourScheme missing{ColourScheme::dark};
    std::string fallback_id{};

    friend bool operator==(const ThemeFallback& left, const ThemeFallback& right) noexcept {
        return left.theme_id == right.theme_id && left.missing == right.missing &&
               left.fallback_id == right.fallback_id;
    }
};

// The shortest phase anything that blinks or flashes may hold, lit or dark:
// with two phases a cycle, at most three flashes in any second (WCAG 2.3.1,
// EN 301 549 9.2.3.1). Every blink interval GUI.Forms takes (ErrorProvider's
// blink_rate among them) is refused or raised to it; caret blink, a thin
// line, is outside the rule and follows the host.
inline constexpr std::chrono::milliseconds minimum_flash_phase{167};

// The smallest pointer target, in device-independent units (WCAG 2.5.8,
// minimum). A mark drawn smaller (a toast's, banner's or callout's close
// mark) takes the pointer in pointer_target_around its drawn box.
inline constexpr double minimum_pointer_target = 24.0;
// `drawn` grown about its centre to at least minimum_pointer_target each
// way; a box already that large is returned as it is.
[[nodiscard]] inline Rect pointer_target_around(Rect drawn) noexcept {
    const double width = drawn.width < minimum_pointer_target ? minimum_pointer_target : drawn.width;
    const double height = drawn.height < minimum_pointer_target ? minimum_pointer_target : drawn.height;
    const Rect target{drawn.x - (width - drawn.width) / 2.0, drawn.y - (height - drawn.height) / 2.0, width, height};
    return target;
}

// The classes of text and of minimum sizes a user may enlarge on their own
// (gui-study item 29): titles (the theme's heading and title fonts),
// captions, body (every other text), monospace, and the theme's minimum
// control sizes.
enum class TextClass : std::uint8_t {
    body,
    caption,
    title,
    monospace,
    minimum_size,
    count,
};

// Each class's user factor, 1 by default: it multiplies that class's scaled
// lengths, after the text scale, and reaches layout as a text-scale change
// does, re-measuring only the controls that read the class
// (Control::reads_text_class). A physical length (`dpx`, gui-study item
// 25; physical_length) is not affected: it resolves from the device pixel
// (device_pixel_size), which no factor reads, as the focus ring's width and
// offset do. Each from 0.5 to 4.
struct GUI_FORMS_API TextClassFactors final {
    double body{1.0};
    double caption{1.0};
    double title{1.0};
    double monospace{1.0};
    double minimum_size{1.0};

    friend constexpr bool operator==(const TextClassFactors& left, const TextClassFactors& right) noexcept {
        return left.body == right.body && left.caption == right.caption && left.title == right.title &&
               left.monospace == right.monospace && left.minimum_size == right.minimum_size;
    }
};

// `factors`' factor for `text_class`; 1 for count.
[[nodiscard]] GUI_FORMS_API double text_class_factor(const TextClassFactors& factors, TextClass text_class) noexcept;

struct GUI_FORMS_API PresentationSettings final {
    double text_scale{1.0};
    // The user's factors per text and size class (gui-study item 29).
    TextClassFactors text_classes{};
    bool high_contrast{};
    bool reduced_motion{};
    bool sound_enabled{true};
    // The application's motion switch (design language §9.4 item 3, T2 E7):
    // off, the theme engine's ambient effects stop and their parts rest at
    // their static poses. Transitions are not affected; reduced motion,
    // the host's preference, ends them.
    bool ambient_motion{true};
    // Reduced transparency: the host's
    // setting where the host reports it (capability
    // presentation_preferences), or the application's. With it, or with
    // high_contrast, a window's backdrop is opaque (WindowBackdropReason).
    bool reduced_transparency{};
    // The system's double-click interval, a perceptual duration in
    // milliseconds: the longest gap between two clicks that the platform
    // counts as one double-click. A control that tells a slow second click
    // from a double-click (a list's label edit) compares against it. The
    // host reports it at attach and again when the system setting changes
    // (HostInputSettingsEvent); each host's source is listed under "Input
    // settings" in docs/user/hosts-and-capabilities.md.
    // `double_click_origin` says whether it is that host value or the stated
    // default. Between 1 and maximum_double_click_milliseconds.
    std::uint32_t double_click_milliseconds{default_double_click_milliseconds};
    SettingOrigin double_click_origin{SettingOrigin::default_value};
    // The drag and hover rectangles and the hover time (PointerSettings),
    // from the host where it reports them (HostInputSettingsEvent),
    // otherwise the Windows-like defaults. Like the double-click interval
    // they are the host's alone.
    PointerSettings pointer{};
    // The caret's blink phase (CaretSettings), from the host where it
    // reports one, otherwise 530 ms; the host's alone. Text boxes read it
    // each time they schedule the next blink.
    CaretSettings caret{};
    // The preferred color scheme (EC3). A change re-resolves every part:
    // a theme's rules may hold for one scheme only.
    ColourScheme colour_scheme{ColourScheme::light};
    // The smallest effective scale controls are contained at (stage VA,
    // decision 5): a contain of controls that would go smaller takes its
    // viewport_fit's below_minimum at this scale instead. Media (Control::
    // shows_media_content) is bounded by its own minimum_scale alone.
    // Above 0 and at most 1.
    double minimum_content_scale{0.5};
    // An assistive technology (a screen reader, or another client of the
    // host's accessibility tree) is attached (CompositorState::
    // assistive_technology): the host's fact alone, with no override. It
    // never changes layout or drawing; an application may read it to say
    // more through its semantics, or to skip work no one would read.
    bool assistive_technology_active{};
    // Absent follows each effective theme's show-diagnostics default.
    // A present value masks the default across the whole window.
    stxlib::Optional<bool> show_diagnostics{};
    friend constexpr bool operator==(const PresentationSettings& left,
                                     const PresentationSettings& right) noexcept {
        return left.text_scale == right.text_scale &&
               left.text_classes == right.text_classes &&
               left.high_contrast == right.high_contrast &&
               left.reduced_motion == right.reduced_motion &&
               left.sound_enabled == right.sound_enabled &&
               left.ambient_motion == right.ambient_motion &&
               left.reduced_transparency == right.reduced_transparency &&
               left.double_click_milliseconds == right.double_click_milliseconds &&
               left.double_click_origin == right.double_click_origin &&
               left.pointer == right.pointer &&
               left.caret == right.caret &&
               left.colour_scheme == right.colour_scheme &&
               left.minimum_content_scale == right.minimum_content_scale &&
               left.assistive_technology_active == right.assistive_technology_active &&
               left.show_diagnostics == right.show_diagnostics;
    }
};

// Throws std::invalid_argument for settings no window takes: a text scale
// or a text class factor outside 0.5 to 4.0 or not finite, a minimum content scale not above 0 or
// above 1, a double-click interval outside 1 to
// maximum_double_click_milliseconds, pointer settings that are not
// valid_pointer_settings, caret settings that are not valid_caret_settings,
// or an origin or scheme outside its enum.
GUI_FORMS_API void validate_presentation_settings(const PresentationSettings& settings);

// The presentation fields one window overrides (APP_WINDOW_RULES_DESIGN
// A.2): each set field wins over the window's own settings, which come from
// its application or its host; an unset field follows them. The
// double-click interval, the pointer settings and the caret settings are
// the host's alone and have no override.
struct GUI_FORMS_API PresentationOverrides final {
    stxlib::Optional<double> text_scale{};
    stxlib::Optional<bool> high_contrast{};
    stxlib::Optional<bool> reduced_motion{};
    stxlib::Optional<bool> sound_enabled{};
    stxlib::Optional<bool> ambient_motion{};
    stxlib::Optional<bool> reduced_transparency{};
    stxlib::Optional<ColourScheme> colour_scheme{};
    stxlib::Optional<bool> show_diagnostics{};

    // Whether no field is set.
    [[nodiscard]] bool empty() const noexcept {
        const bool none = text_scale.absent() && high_contrast.absent() && reduced_motion.absent() &&
                          sound_enabled.absent() && ambient_motion.absent() && reduced_transparency.absent() &&
                          colour_scheme.absent() && show_diagnostics.absent();
        return none;
    }

    friend bool operator==(const PresentationOverrides& left, const PresentationOverrides& right) noexcept {
        return left.text_scale == right.text_scale && left.high_contrast == right.high_contrast &&
               left.reduced_motion == right.reduced_motion && left.sound_enabled == right.sound_enabled &&
               left.ambient_motion == right.ambient_motion &&
               left.reduced_transparency == right.reduced_transparency &&
               left.colour_scheme == right.colour_scheme &&
               left.show_diagnostics == right.show_diagnostics;
    }
};

// `settings` with each field `overrides` sets replaced.
[[nodiscard]] GUI_FORMS_API PresentationSettings overridden_presentation(PresentationSettings settings,
                                                           const PresentationOverrides& overrides) noexcept;

// The screen area one presentation copied: device pixels, the
// rectangles they were copied in, and the time spent only copying them
// (pixel conversion and the native copy, not painting).
struct GUI_FORMS_API PresentedArea final {
    std::uint64_t device_pixels{};
    std::uint64_t rectangles{};
    std::uint64_t copy_nanoseconds{};
};

// A scroll copy (SurfaceRoot::take_scroll_copies): the host moves the pixels
// it holds inside `clip` by `offset`, both in window coordinates and whole
// device pixels, before painting the damage taken with it. Pixels moved from
// outside the clip are never needed: the damage covers what the copy exposed.
struct GUI_FORMS_API ScrollCopy final {
    Rect clip{};
    Point offset{};
};

// Immutable host placement for the newest generation of one live surface.
struct GUI_FORMS_API LiveSurfacePresentation final {
    RuntimeId control{};
    std::shared_ptr<LiveSurface> surface;
    Rect destination{};
    Rect clip{};
    // True when this window last presented the surface at the same
    // destination and clip, so a host whose raster still holds that
    // presentation may copy only copy_region: the surface's presentation
    // region (LiveSurface::acquire_for_presentation) and what uncovered
    // names. False means copy all of clip.
    bool damage_limited{};
    // False when the frame is older than the content the window requires of
    // the surface (Window::require_live_surface_content) and is presented
    // anyway, one present tick after the window waited for it.
    bool paired{true};
    // The bounds, within clip, of what the covers above the surface (overlays
    // and controls painted above it) left since the last present. The
    // raster holds the cover's pixels there, so a damage-limited copy takes
    // the frame there too, whether or not the frame changed. Empty when no
    // cover moved. A control is offered once per clip per present.
    Rect uncovered{};

    // What a damage-limited copy takes: clip's share of changed (the
    // frame's presentation region in window coordinates) united with
    // uncovered.
    [[nodiscard]] Rect copy_region(Rect changed) const noexcept;
};

enum class PaintLeaseState : std::uint8_t {
    clean,
    dirty_queued,
    dirty = dirty_queued,
    rendering,
    ready,
    occluded_dirty,
    rendering_dirty,
};

struct GUI_FORMS_API PaintLeaseSnapshot final {
    PaintLeaseState state{PaintLeaseState::dirty_queued};
    std::uint64_t content_revision{1U};
    std::uint64_t rendered_revision{};
    std::uint64_t presented_revision{};
    std::uint64_t surface_epoch{1U};
    std::uint64_t leases_started{};
    std::uint64_t leases_completed{};
    std::uint64_t leases_abandoned{};
    std::uint64_t reentrant_requests_deferred{};
    std::uint64_t render_wakes_queued{};
    std::uint64_t render_wakes_coalesced{};
    std::uint64_t presentation_receipts_accepted{};
    std::uint64_t presentation_receipts_rejected{};
    bool render_wake_queued{};
    bool dirty_after_render{};
    // The window's surface has a frame in flight (SurfaceRoot::
    // hold_for_present): the window keeps its damage until the surface says
    // the frame is shown or gives it up.
    bool present_held{};
    // Paints declined because a frame was in flight; the damage they were
    // given stayed with the host.
    std::uint64_t paints_held{};
    // Holds the surface ended by showing the frame, and holds it gave up
    // without showing it (torn down, hidden, lost, the window closed).
    std::uint64_t present_holds_shown{};
    std::uint64_t present_holds_released{};
};

// The presentation availability record (stage DP; notes:planning/
// PAINT_PIPELINE_AVAILABILITY.md, M11h-P4 / M12-P4). The baseline contract
// (coherent latest-state presentation: mutation may outpace rendering and
// rendering may outpace presentation, with no unbounded queue and no
// incomplete frame visible) is reported as a version, never as a capability:
// a host that cannot meet it fails attachment. Only optional extensions are
// reported as available or not, and only truthfully. Version 2 (2026-10-13)
// adds damage-preserving partial present to the contract: the host presents
// the bounded rectangle set it paints, not their union.
inline constexpr std::uint32_t paint_contract_version = 2U;

struct GUI_FORMS_API PresentationExtensions final {
    // The host copies a bounded rectangle set to the screen, not its union.
    // Required since contract version 2, and reported for readers of
    // version 1.
    bool partial_present{};
    // Completed private pixels reach the screen without a CPU copy.
    bool zero_copy_import{};
    // The host can tell submission apart from compositor acknowledgement.
    bool presentation_fence{};
    // An opaque platform surface lease exists; no native handle enters the
    // portable control API.
    bool native_surface_lease{};

    friend constexpr bool operator==(const PresentationExtensions& left,
                                     const PresentationExtensions& right) noexcept {
        return left.partial_present == right.partial_present &&
               left.zero_copy_import == right.zero_copy_import &&
               left.presentation_fence == right.presentation_fence &&
               left.native_surface_lease == right.native_surface_lease;
    }
};

// What a host declares when it attaches a window.
struct GUI_FORMS_API PresentationDeclaration final {
    std::uint32_t contract_version{};
    PresentationExtensions extensions;
};

// The record a window publishes: the host's declaration and the live
// paint-lease snapshot. A contract version of zero means no host has
// declared one (a window that is not attached, or a test painter).
struct GUI_FORMS_API PresentationAvailability final {
    std::uint32_t contract_version{};
    PresentationExtensions extensions;
    PaintLeaseSnapshot lease;

    [[nodiscard]] std::string to_json() const;
};

// Proof that one coherent retained transaction finished replaying into a
// host-owned backing surface at a still-current surface epoch.
struct GUI_FORMS_API PaintReceipt final {
    std::uint64_t rendered_revision{};
    std::uint64_t surface_epoch{};

    [[nodiscard]] explicit constexpr operator bool() const noexcept {
        return rendered_revision != 0U && surface_epoch != 0U;
    }
    friend constexpr bool operator==(const PaintReceipt& left,
                                     const PaintReceipt& right) noexcept {
        return left.rendered_revision == right.rendered_revision &&
               left.surface_epoch == right.surface_epoch;
    }
    friend constexpr std::strong_ordering operator<=>(
        const PaintReceipt& left, const PaintReceipt& right) noexcept {
        const std::strong_ordering revision_order =
            left.rendered_revision <=> right.rendered_revision;
        return revision_order != 0
            ? revision_order : left.surface_epoch <=> right.surface_epoch;
    }
};

} // namespace gui_forms
