#pragma once

#include "gui_forms/window.hpp"
#include "gui_forms/event/call_out/call_out.hpp"
#include "../../failure/fail_fast.hpp"
#include "../access/surface_handle_access.hpp"

namespace gui_forms::detail {

// One shown overlay (SurfaceRoot::open_overlay). The window owns the
// overlay root while it shows (owner, 2026-11-05): the attachment holds it
// from open_overlay until close_overlay or revoke, so a caller that drops
// its own handle does not make a shown overlay vanish. The owner control is
// only observed. The window's overlay list and the returned token share the
// attachment; the owner keeps a weak revocable reference to it.
class OverlayAttachment final : public Revocable {
public:
    // `passive`: opened without requiring an enabled owner (a tooltip shown
    // for a disabled control, a toast); disabling the owner keeps it open.
    OverlayAttachment(SurfaceRoot& window, Control::Ptr owner, Control::Ptr overlay, bool passive,
                      bool transient = false)
        : window_(&window), owner_(std::move(owner)), overlay_(std::move(overlay)), passive_(passive),
          transient_(transient) {}

    // recursion-bound: maximum_overlay_depth; stack 0 bytes per level
    void disconnect() noexcept override {
        if (connected_ && window_ != nullptr) {
            SurfaceHandleAccess::close_overlay(*window_, *this);
        }
    }
    [[nodiscard]] bool connected() const noexcept override { return connected_; }
    [[nodiscard]] Control::Ptr owner() const noexcept { return owner_.lock(); }
    [[nodiscard]] Control::Ptr overlay() const noexcept { return overlay_; }
    [[nodiscard]] bool passive() const noexcept { return passive_; }
    [[nodiscard]] Event<>& closed() noexcept { return closed_; }
    // OverlayOptions::transient: a text-scale change may dismiss it. A
    // dialog or modal layer is not transient and is laid out again instead.
    [[nodiscard]] bool transient() const noexcept { return transient_; }
    // The text metrics in force when it opened (the window's composed
    // presentation at open_overlay), which its content measured with. A
    // text-scale change dismisses only transient overlays opened under other
    // metrics: one opened after the write, before the settle, already
    // measured with the new ones.
    void note_opening_metrics(const PresentationSettings& settings) noexcept {
        opened_text_scale_ = settings.text_scale;
        opened_text_classes_ = settings.text_classes;
    }
    [[nodiscard]] bool opened_under(const PresentationSettings& settings) const noexcept {
        if (opened_text_scale_ != settings.text_scale) {
            return false;
        }
        for (std::size_t index = 0U; index < static_cast<std::size_t>(TextClass::count); ++index) {
            const TextClass text_class = static_cast<TextClass>(index);
            if (text_class_factor(opened_text_classes_, text_class) !=
                text_class_factor(settings.text_classes, text_class)) {
                return false;
            }
        }
        return true;
    }
    void revoke(bool publish_closed = true) noexcept {
        connected_ = false;
        window_ = nullptr;
        // Revocation is teardown: a closed listener's exception is reported
        // and stops the process (STXC A5, class (b)).
        // The attachment is held by its caller (the window's list or a
        // token) across the revocation: held.
        if (publish_closed) {
            detail::call_out_held_failing_fast("overlay.revoke", closed_);
        }
        owner_.reset();
        overlay_.reset();
    }
    // The close's own event: the attachment is held by the window's caller
    // (close_overlay), which tests its own survival afterwards.
    void publish_closed() { detail::call_out_last(closed_); }

private:
    SurfaceRoot* window_{};
    Control::WeakPtr owner_;
    // Owned until revoke; close_overlay holds its own reference through the
    // detach, so the root leaves the window before it can be destroyed.
    Control::Ptr overlay_;
    bool connected_{true};
    bool passive_{};
    bool transient_{false};
    double opened_text_scale_{1.0};
    TextClassFactors opened_text_classes_{};
    Event<> closed_;
};

} // namespace gui_forms::detail
