#pragma once

#include "../../application/transient_window.hpp"

#include "gui_forms/host/types/host_types.hpp"
#include "gui_forms/window.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>

#include <stxlib/optional.hpp>

namespace gui_forms::detail {

// A window's warm Popup windows (owner, 2026-11-08: APP_WINDOW_RULES_DESIGN
// Part S; menus are Popups). Window keeps one; slot i holds at most one
// TransientWindow of kind popup, opened hidden on the slot's first show and
// kept, hidden between shows, until the window goes or the host closes it.
// Bounds are the owner's client coordinates; the standby places them on the
// desktop through the owner's frame (desktop_placement). UI thread only.
class PopupStandby final : public PopupInputForward {
public:
    explicit PopupStandby(Window& owner) noexcept : owner_(owner) {}
    PopupStandby(const PopupStandby&) = delete;
    PopupStandby& operator=(const PopupStandby&) = delete;
    // The owner's popup_input_forward_ names this standby by address.
    PopupStandby(PopupStandby&&) = delete;
    PopupStandby& operator=(PopupStandby&&) = delete;
    ~PopupStandby() = default;

    [[nodiscard]] bool show(std::size_t slot, const Control::Ptr& content, Rect bounds);
    // Opens the slot's window hidden when it has none; false when the run
    // refuses (Window::prepare_popup_window).
    [[nodiscard]] bool prepare(std::size_t slot);
    [[nodiscard]] bool move(std::size_t slot, Rect bounds);
    void hide(std::size_t slot) noexcept;
    [[nodiscard]] Window* model(std::size_t slot) const noexcept;
    // The slot's window rectangle in the owner's client coordinates while
    // it shows (where the host placed it, after the work-area move); none
    // otherwise (Window::shown_popup_window).
    [[nodiscard]] stxlib::Optional<Rect> client_bounds(std::size_t slot) const;
    // The work area under `client_point` in the owner's client coordinates
    // (Window::popup_work_area).
    [[nodiscard]] stxlib::Optional<Rect> work_area(Point client_point);
    [[nodiscard]] Event<std::size_t>& closed() noexcept { return closed_; }
    // The slot whose model takes the owner's keys and text (the owner's
    // popup_input_forward_ names this standby while one is set).
    void forward_slot(std::size_t slot) noexcept { forward_slot_ = slot; }
    // The forwarded slot's model takes the event first: false when no model
    // shows there, or the model is the owner itself.
    bool forward_key(const KeyEvent& event) override;
    bool forward_text(const TextInputEvent& event) override;

private:
    // A slot's window closed under the standby (its owner closed, or the
    // host destroyed it); raised to closed() when it was showing.
    struct SlotClosed final {
        PopupStandby* standby{};
        std::size_t slot{};

        void operator()() const;
    };
    struct PopupSlot final {
        std::unique_ptr<TransientWindow> window{};
        SubscriptionToken closed{};
    };

    // The slot's open window, opening it hidden when it has none; null
    // when the run refuses.
    [[nodiscard]] TransientWindow* slot_window(std::size_t slot);
    void slot_closed(std::size_t slot);

    Window& owner_;
    // Slot i is menu depth i; a slot's window lives from its first show.
    std::array<PopupSlot, Window::maximum_popup_windows> slots_{};
    std::uint64_t serial_{};
    std::size_t forward_slot_{};
    // The monitor table's storage, reused by every placement.
    HostMonitorResult monitors_{};
    Event<std::size_t> closed_;
};

} // namespace gui_forms::detail
