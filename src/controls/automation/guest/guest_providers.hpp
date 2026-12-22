#pragma once

// GUI.Forms guest providers, the core's side (guest automation, G6; the
// public half is gui_forms/automation/guests/guest_providers.hpp): the
// registered guests, their tools under their instance IDs, and the calls
// routed to them. An application's core lists the tools
// (append_guest_provider_specs) and routes a call of one through
// begin_guest_call and step_guest_call; the request it began is held by a
// GuestRouteGuard, which cancels it at the guest when the call ends first.
//
// Thread: the host's UI thread. The registry is guarded by one mutex, and
// no guest slot is called under it.

#include "../tools/automation_tools.hpp"
#include "gui_forms/scheduler/types/scheduler_types.hpp"

#include <chrono>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms::automation::detail {

// The separator of a provider tool's name: "g<instance>__<tool>". '.' is
// outside the tool alphabet (clients rename dotted names), and the
// instance part has no '_', so the first "__" ends it.
inline constexpr std::string_view guest_tool_separator = "__";

// A provider's tool as the host lists it: the instance, the guest's own
// name and the spec under its namespaced name.
struct GuestProviderTool final {
    std::uint64_t instance{};
    std::string guest_tool{};
    ToolSpec spec{};
};

// What a routed call may do at the guest: reads always, never host-wide.
struct GuestRouteOperations final {
    bool act{};
    bool destructive{};
    bool images{};
};

enum class GuestRouteState : std::uint8_t {
    pending,
    finished,
    // The provider was removed, or the guest revoked the call (a detach).
    revoked,
};

struct GuestRoute final {
    GuestRouteState state{GuestRouteState::revoked};
    std::chrono::nanoseconds resume_after{};
    ToolReply reply{};
    // revoked: why, for the reply's hint; empty for the usual reason.
    std::string why{};
};

// A request a routed call began at a guest: cancelled there when the guard
// ends while it is still in flight (the call was cancelled, or the core
// ended it). Moving moves the request.
class GuestRouteGuard final {
public:
    GuestRouteGuard() noexcept;
    ~GuestRouteGuard();
    GuestRouteGuard(const GuestRouteGuard&) = delete;
    GuestRouteGuard& operator=(const GuestRouteGuard&) = delete;
    GuestRouteGuard(GuestRouteGuard&& other) noexcept;
    GuestRouteGuard& operator=(GuestRouteGuard&& other) noexcept;

    [[nodiscard]] bool armed() const noexcept { return armed_; }
    [[nodiscard]] std::uint64_t instance() const noexcept { return instance_; }
    [[nodiscard]] std::uint64_t request() const noexcept { return request_; }
    void arm(std::uint64_t instance, std::uint64_t request) noexcept;
    // The request finished or was revoked: nothing to cancel.
    void disarm() noexcept { armed_ = false; }

private:
    void cancel_if_armed() noexcept;

    std::uint64_t instance_{};
    std::uint64_t request_{};
    bool armed_{};
};

// Moves when a provider is added or removed, or a provider's catalog
// revision moved (read from each guest now).
[[nodiscard]] std::uint64_t guest_provider_generation();
// Appends every provider's tools under their namespaced names.
void append_guest_provider_specs(std::vector<ToolSpec>& specs);
// The provider tool `name` names, into `tool`; false for none.
[[nodiscard]] bool find_guest_provider_tool(std::string_view name, GuestProviderTool& tool);
// Begins `tool` with `arguments_json` at the guest `instance`, under a
// request number this registry dispenses, armed into `guard` while it is in
// flight. `now` is the host's step time, handed to the guest as its clock
// (the guest reads none of its own).
[[nodiscard]] GuestRoute begin_guest_call(std::uint64_t instance, std::string_view tool,
                                          std::string_view arguments_json, const GuestRouteOperations& operations,
                                          FrameTime now, GuestRouteGuard& guard);
// Steps the request `guard` holds at `now`; disarms it when the call ends.
[[nodiscard]] GuestRoute step_guest_call(GuestRouteGuard& guard, FrameTime now);
// A frame time as the guest record's now_ns: nanoseconds from the clock's
// origin, 0 for a time before it.
[[nodiscard]] std::uint64_t guest_clock_ns(FrameTime now) noexcept;

// Called (with `context`) after a provider is added or removed, on the
// thread that changed it: the automation run binds its tools again. One
// hook; installing replaces it, and clearing with another context does
// nothing.
using GuestProviderHook = void (*)(void* context) noexcept;
void install_guest_provider_hook(GuestProviderHook hook, void* context) noexcept;
void clear_guest_provider_hook(const void* context) noexcept;

} // namespace gui_forms::automation::detail
