#pragma once

// GUI.Forms guest automation (notes: work/embedded/PLAN.md, section 8,
// G1 to G5): a guest's automation, offered to whatever embeds it. A guest
// is a GUI.Forms copy inside another program's window, such as a plug-in's
// editor in a DAW. The embedder drives it; the guest never serves anything
// of its own.
//
// - Inert by default (G5): a GuestAutomation opens no endpoint, reads no
//   process stream, launch switch or environment variable, installs no
//   input gate, route observer or other hook, and shows nothing. A guest
//   that makes none, or makes one and is never called, renders and takes
//   input exactly as without it.
// - Scoped (G1): the tools, commands and marks given here are this guest's
//   alone, and a call reaches only the root attached here: no lookup falls
//   back to the active window, the first window or another guest. Guests
//   with the same form, control and command IDs never see each other. The
//   module-wide registry (model_tools.hpp) and marks (automation_marks.hpp)
//   stay the application's; the module's marks also hold in its guests.
// - Driven by the embedder (G2), on the guest's UI thread: begin, step and
//   cancel, keyed by the embedder's own request numbers. Nothing blocks:
//   a call that waits says when to step it next. detach (or attaching
//   another root) moves the attachment generation: new work needs a root,
//   every call in flight is ended and reported revoked once, and nothing
//   the guest owns is reached by a call of an earlier generation.
// - Authority (G4): each call carries the embedder's operations, narrowed by
//   the guest's policy (narrow_guest_operations). Reads, acts, destructive
//   acts and images are each allowed or not; host-wide operations (closing
//   the root, ending the session, giving control back) are out unless both
//   allow them. Destructive and user-only marks are enforced inside the
//   guest, also for an act reached through a batch or a command.
// - Identity: the host dispenses the guest a numeric instance ID when it
//   registers it (bind_instance; guest_providers.hpp on the host side). The
//   root's path, every reply and the catalog carry it; the guest's own IDs
//   are unique only within the guest.
// - Across copies (G3): c_record() is the gf_guest_automation_callbacks record
//   (gui_forms/c/gf_abi_guest.h) a host of any GUI.Forms version drives with JSON
//   text, so no C++ object crosses between the copies.
//
// A build without the automation (GUI_FORMS_MCP off, or high integrity)
// keeps the declarations: begin answers not_in_this_build and the catalog is
// empty.
//
// Thread: the guest's UI thread, for every member. The embedder outlives
// nothing here: it removes the guest's provider before destroying it.

#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/automation/tools/model_tools.hpp"
#include "gui_forms/export/application_export.hpp"
#include "gui_forms/scheduler/types/scheduler_types.hpp"
#include "gui_forms/semantics/types/semantic_types.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

struct gf_guest_automation_callbacks;

namespace gui_forms {
class Command;
class Window;
} // namespace gui_forms

namespace gui_forms::automation {

// What a call may do (G4). The defaults are what an embedder that says
// nothing allows: reads only.
struct GUI_FORMS_API GuestOperations final {
    bool read{true};
    bool act{};
    bool destructive{};
    bool images{};
    // Closing the root, ending the guest's session, giving control back.
    bool host_wide{};
};

// Each of `embedder`'s operations that `policy` also allows.
[[nodiscard]] GUI_FORMS_API GuestOperations narrow_guest_operations(const GuestOperations& embedder,
                                                                    const GuestOperations& policy) noexcept;

enum class GuestCallState : std::uint8_t {
    // Step it again after resume_after.
    pending,
    // reply_json holds the reply.
    finished,
    // Not started, or no longer in flight: `refusal` says why.
    refused,
};

enum class GuestRefusal : std::uint8_t {
    none,
    // No root is attached.
    not_attached,
    // The request number is in flight already.
    request_in_flight,
    // No call has the request number.
    unknown_request,
    // A detach (or another root) ended the call; said once.
    revoked,
};

struct GUI_FORMS_API GuestCallStep final {
    GuestCallState state{GuestCallState::refused};
    GuestRefusal refusal{GuestRefusal::none};
    std::chrono::nanoseconds resume_after{};
    // One JSON object: {"instance", "generation", "request", "ok", then
    // "text", "structured" and "images" when ok, or "error", "message",
    // "hint", "detail" and "text" when not}.
    std::string reply_json{};
};

// The bound of one reply's JSON; a larger reply is replaced by a failure
// that says so.
inline constexpr std::size_t maximum_guest_reply_bytes = 8U * 1024U * 1024U;

class GUI_FORMS_API GuestAutomation final : public LibraryAllocated {
public:
    // `policy` bounds every call's operations, whatever the embedder allows;
    // the default allows reads only, so a guest opts in to being driven.
    explicit GuestAutomation(GuestOperations policy = GuestOperations{});
    // Ends every call (detach) and gives the held commands back.
    ~GuestAutomation();
    GuestAutomation(const GuestAutomation&) = delete;
    GuestAutomation& operator=(const GuestAutomation&) = delete;
    GuestAutomation(GuestAutomation&&) = delete;
    GuestAutomation& operator=(GuestAutomation&&) = delete;

    // ---- the root ----

    // Attaches `root` under `root_id` (1 to 64 bytes of ASCII letters,
    // digits, '_', '-' and '.'; empty: "root"), detaching any root first.
    // The path the model sees is "g<instance>.<root_id>" once the host gave
    // an instance ID. A new attachment generation begins. False, attaching
    // nothing (and leaving any earlier root detached), for an invalid ID or
    // in a build without the automation.
    bool attach(Window& root, std::string_view root_id = {});
    // Detaches the root: the generation moves, every call in flight ends
    // and is reported revoked to its next step, and new calls are refused
    // until a root is attached. Nothing when none is.
    void detach() noexcept;
    [[nodiscard]] bool attached() const noexcept;
    [[nodiscard]] std::uint64_t generation() const noexcept;

    // The host's instance ID (once; 0 or a second, different ID is refused).
    bool bind_instance(std::uint64_t instance_id) noexcept;
    [[nodiscard]] std::uint64_t instance_id() const noexcept;

    // ---- the guest's own tools, commands and marks (G1) ----

    [[nodiscard]] ModelToolRegistration register_tool(const ModelToolSpec& spec, ModelToolHandler handler,
                                                      void* context);
    bool unregister_tool(const char* name);
    // Offers `command` (it needs a stable ID) as this guest's tool, and
    // withdraws it from the module's list. remove_command gives it back.
    bool add_command(Command& command);
    void remove_command(const Command& command) noexcept;
    bool set_action_destructive(const char* stable_id, SemanticAction action, bool destructive);
    bool set_command_hidden(const char* stable_id, bool hidden);
    bool require_user_step(const char* stable_id, const char* what_user_must_do);
    void complete_user_step(const char* stable_id) noexcept;

    // ---- the call machine (G2) ----

    // Changes whenever the catalog does.
    [[nodiscard]] std::uint64_t revision() const;
    // The catalog: {"instance", "revision", "attached", "tools": [...]},
    // replacing `json`.
    void catalog(std::string& json) const;
    // Starts the call `request` (the embedder's number) of `tool`. `now`
    // is the embedder's clock, the time the guest window is turned at; the
    // record's slots pass the embedder's now_ns here, and nothing in the
    // guest reads a clock of its own.
    [[nodiscard]] GuestCallStep begin(std::uint64_t request, std::string_view tool, std::string_view arguments_json,
                                      const GuestOperations& operations, FrameTime now);
    [[nodiscard]] GuestCallStep step(std::uint64_t request, FrameTime now);
    // Ends the call `request`; nothing for one not in flight.
    void cancel(std::uint64_t request) noexcept;
    // Whether no call is in flight and no revocation waits to be said.
    [[nodiscard]] bool drained() const noexcept;

    // ---- across copies (G3) ----

    // This guest's C record, valid while the guest lives.
    [[nodiscard]] const gf_guest_automation_callbacks& c_record() const noexcept;

    struct State;

private:
    std::unique_ptr<State> state_;
};

} // namespace gui_forms::automation
