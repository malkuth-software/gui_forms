#pragma once

// The guest's platform seam (gui_forms/guest/guest_surface.hpp): what a
// GuestSurface asks of the one native host its build has. The native host
// defines make_guest_host (Windows: windows_guest.inc; macOS:
// macos_guest.mm; X11: linux_guest.cpp), in a guest build only
// (GUI_FORMS_GUEST_BUILD).
//
// Holder: GuestSurface's state holds one GuestHost from its first
// successful attach to its destruction, which waits for the end of the
// thread's outermost guest turn when one is open (GuestTurnScope,
// core/failure/fail_fast.hpp): every native callback of a host is a
// fail-fast gate, and so a turn; a callback the embedder's loop makes into a
// host directly (GuestLoopCall) opens one itself. The host owns the guest's Window
// from then on (the native hosts own their models), and destroys it with
// itself.

#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/guest/guest_surface.hpp"

#include <memory>

namespace gui_forms::detail {

class GuestHost : public LibraryAllocated {
public:
    GuestHost() noexcept {}
    virtual ~GuestHost();
    GuestHost(const GuestHost&) = delete;
    GuestHost& operator=(const GuestHost&) = delete;

    // Moves the native child, made by make_guest_host and since detached,
    // under `parent` and shows it (painted first). surface_lost only when
    // the child, destroyed with an earlier parent, could not be made again.
    [[nodiscard]] virtual GuestAttachStatus reattach(const GuestParent& parent) = 0;
    // Hides the child and takes it out of its parent, keeping it.
    virtual void detach() noexcept = 0;
    // The embedder's size, logical units at the parent's scale.
    virtual void set_size(Size size) = 0;
    // One non-blocking turn (X11, pumped); nothing elsewhere.
    [[nodiscard]] virtual GuestPump pump() = 0;
    // Its GuestSurface was destroyed inside a turn and the host goes at the
    // outermost turn's end: it lets go now of what is the embedder's (X11:
    // the loop's watches and timer, and the loop itself), detached already.
    virtual void retire() noexcept {}

    // Where the host says that the parent went while attached (set by
    // GuestSurface once it holds the host).
    void report_parent_loss_to(const GuestLoopCall sink) noexcept { parent_loss_ = sink; }

protected:
    // The parent went while attached: the host has taken its child out of
    // the parent, as detach does, before it calls this. UI thread.
    void parent_lost() const noexcept { parent_loss_(); }

private:
    GuestLoopCall parent_loss_{};
};

// make_guest_host's answer: attached with the host; or a refusal, with no
// host when the model stayed with the caller, or with the host that took
// the model when the refusal came after (the guest is then lost, its
// window still alive in that host).
struct GuestHostMade final {
    GuestAttachStatus status{GuestAttachStatus::host_refused};
    std::unique_ptr<GuestHost> host{};
};

// Makes the native child under `parent` at `size`, for `model`, which it
// takes once it makes the native host (GuestHostMade). UI thread.
[[nodiscard]] GuestHostMade make_guest_host(std::unique_ptr<Window>& model, const GuestParent& parent,
                                            const GuestOptions& options, Size size);

// ---- the module's guests (guest_module.cpp) ----------------------------------------

// A release a native host registers for the module's last guest
// (Windows: its window class). Runs once, on the UI thread.
using GuestModuleRelease = void (*)() noexcept;

// Registers `release` once (a second registration of the same function is
// ignored) until the module's last guest has run it. At most eight.
void guest_module_on_release(GuestModuleRelease release) noexcept;

// One GuestSurface's share of the module: the first holds the module's
// release (stxlib::hold_module_release); the last, at its destruction,
// releases what the module keeps for every guest (the registered releases,
// the shared worker pool, the renderer's caches) and permits STXlib's
// release of the module's memory at its unload (stxlib/module_release.hpp).
class GuestModuleUse final {
public:
    GuestModuleUse() noexcept;
    ~GuestModuleUse();
    GuestModuleUse(const GuestModuleUse&) = delete;
    GuestModuleUse& operator=(const GuestModuleUse&) = delete;
};

// How many guests of this module are alive.
[[nodiscard]] std::uint32_t live_guests() noexcept;

} // namespace gui_forms::detail
