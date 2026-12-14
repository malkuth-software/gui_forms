#pragma once

// GUI.Forms preview availability: the one rule between a producer that has
// something to show and the host that shows it (owner, 2026-12-11: "the
// toolkit says 'im cool if you want to ask for an update now'"; 2026-12-12:
// "make it general").
//
// The producer holds a need to publish open for as long as the host cannot
// take a frame; newer content replaces whatever is waiting behind it. The
// host grants one publication opportunity whenever it can take a frame.
// Neither side can demand: need() never presents, never paints and never
// calls back, and grant() refuses unless a need is open. A grant stays
// outstanding until the host has taken what it granted (painted it, or the
// presenter reported it shown) or the producer declines it; no second
// grant is issued meanwhile, and never two for one display frame.
//
// Two ends of one mechanism:
// - retained (a control's preview, Plan Paint's floating shape): a grant
//   satisfies the need; the next change opens it again. At rest the gate is
//   closed and the host schedules nothing.
// - continual (a live surface's producer, PlaySuite's PacedFrames): the
//   need stays open across grants until the producer withdraws it, so it
//   is granted once per frame the host takes, the newest frame replacing
//   the unshown one.
//
// The gate decides; it schedules nothing and keeps no clock. Its hosts are
// FramePublication on a control's window and LiveSurfacePacer on a live
// surface. need() may be called from any thread (LiveSurfacePacer::arm);
// every other call stays on the thread that owns the host side.

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/scheduler/types/scheduler_types.hpp"

#include <atomic>
#include <cstdint>
#include <limits>

namespace gui_forms {

// How a grant treats the need it answers (see above).
enum class PublicationMode : std::uint8_t {
    retained,
    continual,
};

// One grant's identity: issued by PublicationGate::grant, never zero, never
// reused, so a late release of an earlier grant cannot end a newer one.
struct GUI_FORMS_API PublicationTicket final {
    std::uint64_t value{};

    [[nodiscard]] explicit operator bool() const noexcept { return value != 0U; }
    [[nodiscard]] bool operator==(const PublicationTicket& other) const noexcept { return value == other.value; }
};

class GUI_FORMS_API PublicationGate final {
public:
    explicit PublicationGate(PublicationMode mode = PublicationMode::retained) noexcept : mode_(mode) {}
    ~PublicationGate() = default;
    PublicationGate(const PublicationGate&) = delete;
    PublicationGate& operator=(const PublicationGate&) = delete;
    PublicationGate(PublicationGate&&) = delete;
    PublicationGate& operator=(PublicationGate&&) = delete;

    [[nodiscard]] PublicationMode mode() const noexcept { return mode_; }

    // -- the producer --------------------------------------------------

    // Opens the need (or keeps it open). Any thread; nothing is called.
    void need() noexcept { need_.store(true, std::memory_order_release); }
    // Closes the need: the producer has nothing more to show. An
    // outstanding grant stays until it is released.
    void withdraw() noexcept { need_.store(false, std::memory_order_release); }
    [[nodiscard]] bool needed() const noexcept { return need_.load(std::memory_order_acquire); }

    // -- the host ------------------------------------------------------

    // The host should offer an opportunity at its next frame: a need is
    // open and no grant is outstanding. False at rest, so an idle producer
    // costs no wake.
    [[nodiscard]] bool wants_opportunity() const noexcept { return needed() && !outstanding_; }
    // `frame` already had its grant: one grant per display frame, however
    // fast the producer changes or the host asks.
    [[nodiscard]] bool frame_taken(FrameTime frame) const noexcept { return issued_ != 0U && frame <= last_frame_; }

    // The host's one opportunity for the display frame shown at `frame`:
    // a ticket when a need is open, nothing is outstanding and `frame` has
    // not had one; an empty ticket otherwise, the gate unchanged. A
    // retained need closes with the grant.
    [[nodiscard]] PublicationTicket grant(FrameTime frame) noexcept {
        PublicationTicket refused{};
        if (!wants_opportunity() || frame_taken(frame) || serial_ == std::numeric_limits<std::uint64_t>::max()) {
            return refused;
        }
        if (mode_ == PublicationMode::retained) {
            withdraw();
        }
        ++serial_;
        ++issued_;
        last_frame_ = frame;
        outstanding_ = PublicationTicket{serial_};
        return outstanding_;
    }
    // The granted content was taken (painted, or reported shown), or the
    // producer declined the grant. False, and nothing changed, for any
    // ticket but the outstanding one.
    bool release(PublicationTicket ticket) noexcept {
        if (!ticket || !(ticket == outstanding_)) {
            return false;
        }
        outstanding_ = PublicationTicket{};
        return true;
    }
    // Ends the need and the outstanding grant: the producer's owner left
    // its window, or a terminal event supersedes what was waiting.
    // Tickets issued before stay unreleasable; the frame guard stays.
    void revoke() noexcept {
        withdraw();
        outstanding_ = PublicationTicket{};
    }

    [[nodiscard]] PublicationTicket outstanding() const noexcept { return outstanding_; }
    // How many grants the gate issued, and the display frame of the last.
    [[nodiscard]] std::uint64_t grants() const noexcept { return issued_; }
    [[nodiscard]] FrameTime last_granted_frame() const noexcept { return last_frame_; }

private:
    PublicationMode mode_;
    std::atomic<bool> need_{};
    PublicationTicket outstanding_{};
    std::uint64_t serial_{};
    std::uint64_t issued_{};
    FrameTime last_frame_{};
};

} // namespace gui_forms
