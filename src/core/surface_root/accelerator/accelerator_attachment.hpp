#pragma once

#include "gui_forms/window.hpp"
#include "gui_forms/event/call_out/call_out.hpp"
#include "../access/surface_handle_access.hpp"
#include "gui_forms/detail/fail_fast_gate.hpp"

namespace gui_forms::detail {

class AcceleratorAttachment final : public Revocable {
public:
    AcceleratorAttachment(SurfaceRoot& window, Component& owner, KeyGesture gesture,
                          std::function<bool()> callback,
                          AcceleratorOptions options)
        : window_(&window), owner_(&owner), gesture_(gesture),
          callback_(std::move(callback)), options_(options) {}

    void disconnect() noexcept override {
        if (connected_ && (window_ != nullptr)) {
            SurfaceHandleAccess::close_accelerator(*window_, *this);
        }
    }
    [[nodiscard]] bool connected() const noexcept override { return connected_; }
    [[nodiscard]] Component* owner() const noexcept { return owner_; }
    [[nodiscard]] KeyGesture gesture() const noexcept { return gesture_; }
    [[nodiscard]] AcceleratorOptions options() const noexcept { return options_; }
    // The callback is application code, called behind the fail-fast gate.
    bool invoke() { return callback_ && detail::call_out_last_gated("accelerator.invoke", callback_); }
    void revoke() noexcept {
        connected_ = false;
        window_ = nullptr;
        owner_ = nullptr;
        callback_ = {};
    }

private:
    SurfaceRoot* window_{};
    Component* owner_{};
    KeyGesture gesture_{};
    std::function<bool()> callback_;
    AcceleratorOptions options_{};
    bool connected_{true};
};

} // namespace gui_forms::detail
