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
    OverlayAttachment(SurfaceRoot& window, Control::Ptr owner, Control::Ptr overlay, bool passive)
        : window_(&window), owner_(std::move(owner)), overlay_(std::move(overlay)), passive_(passive) {}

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
    Event<> closed_;
};

} // namespace gui_forms::detail
